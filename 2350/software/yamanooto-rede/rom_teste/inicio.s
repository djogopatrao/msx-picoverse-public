; Cabeçalho da ROM e rotinas rápidas do teste das portas de rede.
; Só instruções do Z80; roda em qualquer MSX com 8 KB de RAM.
        .module inicio
        .globl  _principal
        .area   _HEADER (ABS)
        .org    0x4000
        .db     0x41, 0x42              ; "AB"
        .dw     inicio
        .dw     0, 0, 0, 0, 0, 0

        .area   _CODE
inicio: di
        ld      sp, #0xF380
        ld      a, #0xC9                ; RET: solta ganchos de outras ROMs,
        ld      (0xFD9F), a             ; que usam a RAM que vamos ocupar
        ld      (0xFD9A), a

        ; Põe este cartucho também na página 2 (0x8000), para alcançar o SCC
        call    0x0138                  ; RSLREG
        rrca
        rrca
        and     #3
        ld      c, a
        ld      b, #0
        ld      hl, #0xFCC1             ; EXPTBL
        add     hl, bc
        ld      a, (hl)
        and     #0x80
        or      c
        ld      c, a
        inc     hl
        inc     hl
        inc     hl
        inc     hl                      ; SLTTBL
        ld      a, (hl)
        and     #0x0C
        or      c
        ld      h, #0x80
        call    0x0024                  ; ENASLT
        ei
        call    _principal
fim:    jr      fim

; void bios_chput(char c)
_bios_chput::
        jp      0x00A2
; void bios_posicao(uint8_t x, uint8_t y): colunas e linhas a partir de 1
_bios_posicao::
        ld      h, a
        jp      0x00C6
; void bios_texto40(void)
_bios_texto40::
        ld      a, #40
        ld      (0xF3AE), a
        xor     a
        ld      (0xF3DE), a             ; CNSDFG: sem as teclas de função
        push    ix                      ; a SUB-ROM do MSX2 pode mudar IX
        call    0x006C                  ; INITXT
        pop     ix
        ret
; uint8_t bios_tecla(void): 0 se nenhuma
_bios_tecla::
        call    0x009C                  ; CHSNS
        ld      a, #0
        ret     z
        jp      0x009F                  ; CHGET
; void bios_cpu(uint8_t modo): só no turbo R
_bios_cpu::
        or      #0x80                   ; acende o LED conforme o modo
        push    ix
        push    iy
        call    0x0180                  ; CHGCPU
        pop     iy
        pop     ix
        ret

; void bloco_enviar(const uint8_t *p): 255 bytes com OTIR
_bloco_enviar::
        ld      bc, #0xFF5D
        otir
        ret
; void bloco_receber(uint8_t *p): 256 bytes com INIR
_bloco_receber::
        ld      bc, #0x005D
        inir
        ret

; --------------------------------------------------------------- flash
; Rotina copiada para a RAM: numa flash de verdade, a ROM fica ilegível enquanto
; apaga ou grava. Só usa saltos relativos.
;   _fl_apagar != 0: apaga o setor de _fl_destino
;   _fl_apagar == 0: grava 32 bytes de _fl_origem em _fl_destino (alinhado em 32)
; Guarda em _fl_t0 a hora do comando final (relógio do Pico).
_flash_rotina::
        ld      a, #0x10                ; ENAR: escritas vão para a flash
        ld      (0x7FFF), a
        ld      a, #0xAA
        ld      (0x4AAA), a
        ld      a, #0x55
        ld      (0x4555), a
        ld      hl, (_fl_destino)
        ld      a, (_fl_apagar)
        or      a
        jr      nz, 1$
        ld      (hl), #0x25             ; gravação por buffer
        ld      (hl), #31
        ex      de, hl
        ld      hl, (_fl_origem)
        ld      bc, #32
        ldir
        dec     hl
        ld      b, (hl)                 ; último byte: o que se espera ler no fim
        ex      de, hl
        dec     hl
        ld      c, #0x29
        jr      2$
1$:     ld      a, #0x80
        ld      (0x4AAA), a
        ld      a, #0xAA
        ld      (0x4AAA), a
        ld      a, #0x55
        ld      (0x4555), a
        ld      bc, #0xFF30
2$:     ld      a, #9                   ; RELOGIO
        out     (0x5C), a
        ld      de, #_fl_t0
3$:     in      a, (0x5D)
        ld      (de), a
        inc     de
        ld      a, e
        cp      #<(_fl_t0 + 4)
        jr      nz, 3$
        ld      (hl), c                 ; começa a apagar ou gravar
        ld      c, #8                   ; limite: 8 x 65536 leituras, uns 7 s no Z80
        ld      de, #0                  ; (apagar um setor real passa de 1 s)
4$:     ld      a, (hl)
        cp      b
        jr      z, 5$
        dec     de
        ld      a, d
        or      e
        jr      nz, 4$
        dec     c
        jr      nz, 4$
        ld      (hl), #0xF0             ; não gravou: cancela e avisa
        ld      a, #1
        ld      (_fl_falha), a
5$:     xor     a
        ld      (0x7FFF), a
        ret
_flash_rotina_fim::

; void flash_copiar(void); void flash_executar(void)
_flash_copiar::
        ld      hl, #_flash_rotina
        ld      de, #fl_ram
        ld      bc, #_flash_rotina_fim - _flash_rotina
        ldir
        ret
_flash_executar::
        jp      fl_ram

        .area   _DATA
_fl_destino::   .ds     2
_fl_origem::    .ds     2
_fl_apagar::    .ds     1
_fl_t0::        .ds     4
_fl_falha::     .ds     1
fl_ram:         .ds     112
_fl_fim::
