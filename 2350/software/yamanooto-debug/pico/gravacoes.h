// Diário das gravações na flash: o mesmo formato e o mesmo código do yamanooto-rede, para os dois firmwares lerem as
// gravações um do outro. Mudou lá, mude aqui. Testado por tests/gravacoes.c.
#define YAMA_FLASH_SIZE             (8u * 1024u * 1024u)
#define YAMA_PSRAM_BASE             0x11000000u
#define YAMA_SAVE_STORAGE_SIZE      (4u * 1024u * 1024u)
#define YAMA_SAVE_STORAGE_OFFSET    (PICO_FLASH_SIZE_BYTES - YAMA_SAVE_STORAGE_SIZE)
#define YAMA_SAVE_RECORD_SIZE       512u
#define YAMA_SAVE_PAGE_SIZE         256u
#define YAMA_FLASH_PAGE_COUNT       (YAMA_FLASH_SIZE / YAMA_SAVE_PAGE_SIZE)
#define YAMA_FLASH_DIRTY_BYTES      (YAMA_FLASH_PAGE_COUNT / 8u)
#define YAMA_SAVE_MAGIC             0x32424D59u  // "YMB2"; a v1.20 usa "YMAS"
#define YAMA_SAVE_HALF_SIZE         (YAMA_SAVE_STORAGE_SIZE / 2u)
#define YAMA_SAVE_RECORDS           (YAMA_SAVE_HALF_SIZE / YAMA_SAVE_RECORD_SIZE)
#define YAMA_SAVE_TYPE_HEADER       4u           // address = geração
#define YAMA_SAVE_NONE              0xFFFFFFFFu
// Páginas gravadas esperam na PSRAM, para vários bytes virarem um registro só. Vão
// ao diário quando outra página é gravada ou depois deste tempo sem gravações, de
// preferência com o MSX parado numa leitura do cartucho: gravar para os dois
// núcleos por cerca de 1 ms, e assim nenhuma escrita dele se perde.
#define YAMA_SAVE_WAIT_READ_US      20000u
#define YAMA_SAVE_WAIT_IDLE_US      250000u
#define YAMA_SAVE_TYPE_PAGE         1u
#define YAMA_SAVE_TYPE_ERASE        2u
#define YAMA_SAVE_TYPE_CHIP_ERASE   3u
#define YAMA_FLASH_BUFFER_SIZE      32u

typedef enum {
    YAMA_FLASH_READ,
    YAMA_FLASH_UNLOCK_2,
    YAMA_FLASH_COMMAND,
    YAMA_FLASH_PROGRAM,
    YAMA_FLASH_ERASE_UNLOCK_1,
    YAMA_FLASH_ERASE_UNLOCK_2,
    YAMA_FLASH_ERASE_COMMAND,
    YAMA_FLASH_AUTOSELECT,
    YAMA_FLASH_CFI,
    YAMA_FLASH_BUFFER_COUNT,
    YAMA_FLASH_BUFFER_DATA,
    YAMA_FLASH_BUFFER_CONFIRM,
} yama_flash_state_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t rom_signature;
    uint32_t address;
    uint8_t type;
    uint8_t reserved[3];
    uint32_t check;             // do registro inteiro, com este campo em 0
} yama_save_record_header_t;

typedef struct {
    uint32_t offset;
    const uint8_t *data;
    size_t length;
    bool erase;
} yama_flash_storage_op_t;

static uint8_t *flash_image = NULL;
static uint8_t flash_dirty_pages[YAMA_FLASH_DIRTY_BYTES];
static yama_flash_state_t flash_state = YAMA_FLASH_READ;
static uint32_t flash_rom_signature = 0;
static uint32_t save_half = 0;               // metade em uso
static uint32_t save_generation = 0;
static uint32_t save_record_cursor = 0;      // próximo registro livre nela
static uint32_t save_pending_page = YAMA_SAVE_NONE;
static uint32_t save_pending_us = 0;
static bool save_by_name = false;            // ver YAMA_SAVE_BY_NAME_FLAG
static uint32_t flash_buffer_sector = 0;
static uint32_t flash_buffer_page = 0;
static uint8_t flash_buffer_count = 0;
static uint8_t flash_buffer_index = 0;
static uint8_t flash_buffer[YAMA_FLASH_BUFFER_SIZE];

static inline void __not_in_flash_func(yama_flash_page_set_dirty)(uint32_t page);
static void __not_in_flash_func(yama_flash_mark_dirty_range)(uint32_t address, uint32_t size);

static void __no_inline_not_in_flash_func(yama_flash_storage_callback)(void *param)
{
    const yama_flash_storage_op_t *op = (const yama_flash_storage_op_t *)param;
    if (op->erase)
        flash_range_erase(op->offset, op->length);
    else
        flash_range_program(op->offset, op->data, op->length);
}

static bool yama_flash_storage_execute(yama_flash_storage_op_t *op, uint32_t timeout_ms)
{
    return flash_safe_execute(yama_flash_storage_callback, op, timeout_ms) == PICO_OK;
}

static uint32_t yama_hash(uint32_t hash, const uint8_t *data, uint32_t size)
{
    for (uint32_t index = 0; index < size; ++index)
        hash = (hash ^ data[index]) * 16777619u;
    return hash;
}

// Dono do diário: o conteúdo da ROM ou, com YAMA_SAVE_BY_NAME_FLAG, só o nome dela,
// para as gravações passarem de uma versão do jogo para a outra.
static uint32_t yama_rom_signature(void)
{
    if (save_by_name)
        return ~yama_hash(2166136261u, rom, ROM_NAME_MAX);
    return yama_hash(2166136261u, rom_base, active_rom_size) ^ active_rom_size;
}

static const uint8_t *yama_save_record(uint32_t half, uint32_t index)
{
    return (const uint8_t *)(XIP_BASE + YAMA_SAVE_STORAGE_OFFSET + half * YAMA_SAVE_HALF_SIZE +
                             index * YAMA_SAVE_RECORD_SIZE);
}

static uint32_t yama_save_check(const uint8_t *record)
{
    yama_save_record_header_t header;
    memcpy(&header, record, sizeof(header));
    header.check = 0u;
    uint32_t hash = yama_hash(2166136261u, (const uint8_t *)&header, sizeof(header));
    return yama_hash(hash, record + sizeof(header), YAMA_SAVE_RECORD_SIZE - sizeof(header));
}

static bool yama_save_write_at(uint32_t half, uint32_t index, uint8_t type, uint32_t address)
{
    static uint8_t record[YAMA_SAVE_RECORD_SIZE];
    memset(record, 0xFF, sizeof(record));
    yama_save_record_header_t header = {
        .magic = YAMA_SAVE_MAGIC,
        .rom_signature = flash_rom_signature,
        .address = address,
        .type = type,
    };
    memcpy(record, &header, sizeof(header));
    if (type == YAMA_SAVE_TYPE_PAGE)
        memcpy(record + YAMA_SAVE_PAGE_SIZE, flash_image + address, YAMA_SAVE_PAGE_SIZE);
    header.check = yama_save_check(record);
    memcpy(record, &header, sizeof(header));

    yama_flash_storage_op_t op = {
        .offset = YAMA_SAVE_STORAGE_OFFSET + half * YAMA_SAVE_HALF_SIZE + index * YAMA_SAVE_RECORD_SIZE,
        .data = record,
        .length = sizeof(record),
        .erase = false,
    };
    return yama_flash_storage_execute(&op, 1000u);
}

// Cabeçalho íntegro, de qualquer dono.
static bool yama_save_header(uint32_t half, yama_save_record_header_t *header)
{
    const uint8_t *record = yama_save_record(half, 0u);
    memcpy(header, record, sizeof(*header));
    return header->magic == YAMA_SAVE_MAGIC && header->type == YAMA_SAVE_TYPE_HEADER &&
           header->check == yama_save_check(record);
}

static bool yama_save_clear_half(uint32_t half)
{
    const uint32_t *word = (const uint32_t *)yama_save_record(half, 0u);
    uint32_t index = 0;
    while (index < YAMA_SAVE_HALF_SIZE / 4u && word[index] == 0xFFFFFFFFu)
        ++index;
    if (index == YAMA_SAVE_HALF_SIZE / 4u)
        return true;                // já em branco: apagar leva segundos
    yama_flash_storage_op_t erase = {
        .offset = YAMA_SAVE_STORAGE_OFFSET + half * YAMA_SAVE_HALF_SIZE,
        .data = NULL,
        .length = YAMA_SAVE_HALF_SIZE,
        .erase = true,
    };
    return yama_flash_storage_execute(&erase, 10000u);
}

static bool yama_flash_page_differs_from_initial(uint32_t page)
{
    if ((flash_dirty_pages[page / YAMA_SAVE_PAGE_SIZE / 8u] &
         (1u << ((page / YAMA_SAVE_PAGE_SIZE) & 7u))) == 0u)
        return false;

    for (uint32_t index = 0; index < YAMA_SAVE_PAGE_SIZE; ++index)
    {
        uint32_t address = page + index;
        uint8_t initial = address < active_rom_size ? rom_base[address] : 0xFFu;
        if (flash_image[address] != initial)
            return true;
    }
    return false;
}

// Passa as páginas válidas para a metade "half" e, com tudo gravado, a põe em uso.
static bool yama_save_start_half(uint32_t half, uint32_t generation)
{
    uint32_t changed_pages = 0;
    for (uint32_t page = 0; page < YAMA_FLASH_SIZE; page += YAMA_SAVE_PAGE_SIZE)
    {
        // Sobra pelo menos um registro para a próxima gravação.
        if (yama_flash_page_differs_from_initial(page) && ++changed_pages > YAMA_SAVE_RECORDS - 2u)
            return false;
    }
    if (!yama_save_clear_half(half))
        return false;

    uint32_t cursor = 1u;
    for (uint32_t page = 0; page < YAMA_FLASH_SIZE; page += YAMA_SAVE_PAGE_SIZE)
    {
        if (yama_flash_page_differs_from_initial(page) &&
            !yama_save_write_at(half, cursor++, YAMA_SAVE_TYPE_PAGE, page))
            return false;
    }
    if (!yama_save_write_at(half, 0u, YAMA_SAVE_TYPE_HEADER, generation))
        return false;
    save_half = half;
    save_generation = generation;
    save_record_cursor = cursor;
    return true;
}

static bool yama_save_append(uint8_t type, uint32_t address)
{
    if (save_record_cursor >= YAMA_SAVE_RECORDS &&
        !yama_save_start_half(save_half ^ 1u, save_generation + 1u))
        return false;
    // Mesmo se falhar, o registro pode ter ficado pela metade: não o reutiliza.
    return yama_save_write_at(save_half, save_record_cursor++, type, address);
}

static void yama_save_flush(void)
{
    uint32_t page = save_pending_page;
    if (page == YAMA_SAVE_NONE)
        return;
    save_pending_page = YAMA_SAVE_NONE;
    (void)yama_save_append(YAMA_SAVE_TYPE_PAGE, page);
}

static void __not_in_flash_func(yama_save_page_changed)(uint32_t page)
{
    if (page != save_pending_page)
        yama_save_flush();
    save_pending_page = page;
    save_pending_us = time_us_32();
}

// "parado": o MSX espera, em /WAIT, a resposta de uma leitura.
static inline void __not_in_flash_func(yama_save_service)(bool parado)
{
    if (save_pending_page != YAMA_SAVE_NONE &&
        time_us_32() - save_pending_us >= (parado ? YAMA_SAVE_WAIT_READ_US : YAMA_SAVE_WAIT_IDLE_US))
        yama_save_flush();
}

static uint32_t yama_flash_sector_start(uint32_t address)
{
    return address < 0x10000u ? address & ~0x1FFFu : address & ~0xFFFFu;
}

static uint32_t yama_flash_sector_size(uint32_t address)
{
    return address < 0x10000u ? 0x2000u : 0x10000u;
}

static void yama_save_restore_erased(uint32_t address, uint32_t size)
{
    // Com o diário ligado ao nome, a ROM pode ser outra versão: o que ficou dentro
    // da área dela não volta, para não cobrir o código novo.
    if (save_by_name && address < active_rom_size)
    {
        uint32_t skip = active_rom_size - address;
        skip = (skip + YAMA_SAVE_PAGE_SIZE - 1u) & ~(YAMA_SAVE_PAGE_SIZE - 1u);
        if (skip >= size)
            return;
        address += skip;
        size -= skip;
    }
    memset(flash_image + address, 0xFF, size);
    yama_flash_mark_dirty_range(address, size);
}

static void yama_save_restore(void)
{
    yama_save_record_header_t header[2];
    bool valid[2], mine[2];
    save_pending_page = YAMA_SAVE_NONE;
    for (uint32_t half = 0; half < 2u; ++half)
    {
        valid[half] = yama_save_header(half, &header[half]);
        mine[half] = valid[half] && header[half].rom_signature == flash_rom_signature;
    }
    bool second_newer = (int32_t)(header[1].address - header[0].address) > 0;

    if (!mine[0] && !mine[1])
    {
        // Primeira vez deste jogo. Usa uma metade sem dono ou, se não houver, a
        // mais antiga: as gravações do outro jogo ficam na que sobrar.
        uint32_t half = !valid[0] ? 0u : !valid[1] ? 1u : second_newer ? 0u : 1u;
        uint32_t generation = valid[half ^ 1u] ? header[half ^ 1u].address + 1u : 1u;
        save_record_cursor = YAMA_SAVE_RECORDS;     // se falhar, tenta de novo ao gravar
        save_half = half ^ 1u;
        save_generation = generation - 1u;
        (void)yama_save_start_half(half, generation);
        return;
    }

    save_half = mine[0] && !(mine[1] && second_newer) ? 0u : 1u;
    save_generation = header[save_half].address;
    // A geração vale para os dois donos, para se saber qual metade é a mais antiga.
    if (valid[save_half ^ 1u] && (int32_t)(header[save_half ^ 1u].address - save_generation) > 0)
        save_generation = header[save_half ^ 1u].address;
    for (save_record_cursor = 1u; save_record_cursor < YAMA_SAVE_RECORDS; ++save_record_cursor)
    {
        const uint8_t *record = yama_save_record(save_half, save_record_cursor);
        yama_save_record_header_t entry;
        memcpy(&entry, record, sizeof(entry));
        if (entry.magic == 0xFFFFFFFFu)
            break;
        // Um registro interrompido por falta de energia é ignorado.
        if (entry.magic != YAMA_SAVE_MAGIC || entry.rom_signature != flash_rom_signature ||
            entry.address >= YAMA_FLASH_SIZE || entry.check != yama_save_check(record))
            continue;
        if (entry.type == YAMA_SAVE_TYPE_ERASE)
            yama_save_restore_erased(yama_flash_sector_start(entry.address),
                                     yama_flash_sector_size(entry.address));
        else if (entry.type == YAMA_SAVE_TYPE_CHIP_ERASE)
            yama_save_restore_erased(0u, YAMA_FLASH_SIZE);
        else if (entry.type == YAMA_SAVE_TYPE_PAGE && (entry.address & (YAMA_SAVE_PAGE_SIZE - 1u)) == 0u &&
                 !(save_by_name && entry.address < active_rom_size))
        {
            memcpy(flash_image + entry.address, record + YAMA_SAVE_PAGE_SIZE, YAMA_SAVE_PAGE_SIZE);
            yama_flash_page_set_dirty(entry.address / YAMA_SAVE_PAGE_SIZE);
        }
    }
    // Passou de 3/4: abre espaço agora, para não parar o MSX no meio do jogo.
    if (save_record_cursor > YAMA_SAVE_RECORDS / 4u * 3u)
        (void)yama_save_start_half(save_half ^ 1u, save_generation + 1u);
}
