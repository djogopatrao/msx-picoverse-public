# Depurador do MSX real pelo PicoVerse 2350 (prova de conceito)

O firmware normal fica em `../yamanooto`. Os comandos abaixo partem desta pasta.

Firmware Yamanooto com rede mais um depurador por USB, e um servidor MCP que controla o MSX real e o
openMSX com as mesmas ferramentas. **Validado num turbo R real (Z80 e R800) em 27/12/2026**, com o pacote de validação e com jogos comparados ao openMSX.
Não testado: carga no som, sala em rede com paradas e, na placa, as gravações por nome.

| Arquivo | O que é |
|---|---|
| `pico/dbg.h` | núcleo: breakpoints, protocolo. Sem SDK, o mesmo código roda nos testes |
| `pico/monitor.s` | monitor do Z80; `gerar_monitor.py` gera `monitor.h` |
| `pico/yamanooto.c` | cópia do firmware com o depurador entre o barramento e o mapper |
| `tool/servidor_mcp.py` | servidor MCP; `placa.py` e `openmsx.py` são os dois alvos |
| `tool/montar_uf2.py` | junta firmware e ROM num UF2 |
| `tool/simbolos.py`, `tool/tela.py` | símbolos do SDCC (`.map`, e `.sym` para os static); foto do SCREEN 5 pela VRAM |
| `tests/` | `simular.py` (Z80 emulado) e `mcp_completo.py` (MCP, serial e openMSX) |
| `pico/ascii8.h` | mapper ASCII-8, com `montar_uf2.py --ascii8`; validado num MSX real |
| `pico/gravacoes.h` | diário das gravações na flash, igual ao do `yamanooto-rede`; `tests/gravacoes.c` o testa sem hardware |

## Como a parada funciona

Quando o Z80 lê um endereço X com breakpoint, o Pico serve `JP X`. Se ele volta a ler X, X foi mesmo executado, e o Pico
serve `JP monitor`. O monitor aparece em `7C00h` ou `BC00h`, só enquanto parado, e guarda registradores e pilha na memória
do Pico: não usa RAM do MSX. Ao continuar, tudo volta como estava, inclusive interrupções e os bytes abaixo do SP.

## Limites

- Breakpoints só em código do cartucho, de `4000h` a `BFFDh`, menos `7FFAh` a `7FFFh`; até 32.
- Breakpoint sobre dados: o jogo lê um byte errado. É contado e avisado.
- O openMSX não imita a espera do cartucho: no turbo R (Z80), cada leitura custa 917 ns a mais. Não compare tempos.
- O código que roda da RAM não para: só o do cartucho.
- Não há pausa sem breakpoint. Travamento fora do cartucho só sai com reset.
- Com o SP apontando para a ROM de outro slot, AF sai errado.
- `R` e o modo de interrupção não são mostrados. Parado, o som fica na última nota.
- O reset do MSX reinicia o Pico e apaga os breakpoints. Para parar no INIT, `parar_no_reset` grava a lista na flash; ela
  vale só para a partida seguinte. Cabem 256 usos; regravar o UF2 renova.
- Carga do USB no núcleo do som: não medida.

## Usar

    python3 tool/montar_uf2.py jogo.rom                # gera out/jogo_depurador.uf2
    claude mcp add depurador-msx -- python3 "$PWD/tool/servidor_mcp.py"

Jogos com V9990: `abrir_openmsx` com `extensoes: ["gfx9000"]`.

A placa aparece em `/dev/serial/by-id/`; `PVDBG_PORTA` escolhe outra. Nunca abrir a porta a 1200 baud: põe o Pico em
BOOTSEL.

**Energia:** nos Gerbers, o 5 V do slot passa pelo diodo D1 (1N5819) até o trilho `+5V`, que é o próprio VBUS do conector
USB. Com o MSX ligado, um cabo USB comum serve: o diodo impede que a USB alimente o MSX.
Por cautela: ligar o MSX antes do USB, tirar o USB antes de desligar o MSX, e gravar com o cartucho fora do MSX.

**Gravações dos jogos:** ficam ligadas ao nome do arquivo da ROM e passam de um build para o outro, e entre este firmware e o
`yamanooto-rede` com o mesmo nome. A placa guarda as dos dois últimos jogos. O que o jogo grava dentro da área da própria ROM
não volta; para isso, `montar_uf2.py --gravar-por-conteudo`, que perde tudo num build novo.

## Validar e usar de outro computador

`tests/preparar_validacao.py` gera a pasta `out/validacao`, que o computador perto do MSX abre pela rede. Traz o UF2, `LEIA.txt`,
`validar.py`, que testa tudo sem o Claude e grava um relatório, e `ponte.py`, que oferece a placa na rede local:

    PVDBG_PORTA=tcp:ENDEREÇO:2350 PVDBG_SENHA=... python3 tool/servidor_mcp.py

A senha não passa pela rede, mas os dados passam sem cifra. `tests/validar_teste.py` ensaia o
pacote sem hardware; rode antes o `preparar_validacao.py`.

## Compilar e testar

    export SDCC_BIN=PASTA_DO_SDCC/bin          # sdasz80 e sdldz80; dispensável se estiverem no PATH
    python3 pico/gerar_monitor.py
    PICO_SDK_PATH=~/.pico-sdk/sdk/2.3.1 PICO_TOOLCHAIN_PATH=~/.pico-sdk/toolchain/15_2_Rel1 \
      cmake -S pico -B pico/build -Dpicotool_DIR=$HOME/.pico-sdk/picotool/2.3.1/picotool
    cmake --build pico/build -j6
    python3 -m venv .venv && .venv/bin/pip install z80
    .venv/bin/python tests/simular.py
    .venv/bin/python tests/mcp_completo.py

## Protocolo (uma linha por pedido, hexadecimal)

Resposta: `+dados` ou `-motivo`.

| Pedido | Efeito |
|---|---|
| `V [marca]` | versão; devolve a marca |
| `?` | `R` ou `S`, PC, paradas, dados lidos em breakpoint, sequências cortadas |
| `B aaaa [bbbb]`, `D aaaa [bbbb]`, `L` | põe, tira e lista breakpoints; banco `FFFF` = qualquer |
| `A` | a lista atual vale também na próxima partida, uma vez |
| `R` | releituras do R800 ao continuar, e o maior intervalo em µs |
| `K` | os 4 bancos |
| `G`, `W pppp r...` | registradores: PC e 24 bytes (AF HL SP HL' DE' BC' AF' IY IX DE BC IFF/I) |
| `M aaaa n`, `m aaaa dados` | lê ou escreve memória, até 256 bytes |
| `I pppp n`, `O pppp dados` | lê ou escreve porta |
| `C` | continua |

## Próximas etapas

1. Medir a carga no som.
2. Usar a placa como alvo do [msxdbg](https://github.com/djogopatrao/msxdbg), para depurar em C.
3. Enviar a ROM pela USB para a PSRAM ou o cartão SD, sem regravar a flash; registro longo de E/S no SD.
4. VRAM e tela como imagem; canal WiFi.
