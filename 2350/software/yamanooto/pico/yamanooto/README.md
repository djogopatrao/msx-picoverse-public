# Yamanooto com rede (yamanooto-rede 1.1)

Variante do firmware Yamanooto v1.20 do PicoVerse 2350 para jogos de MSX que usam rede. Mantém o
mapper, o SCC, o PSG duplo e o FM, e acrescenta:

- **rede por UDP** em duas portas de E/S, usando o módulo ESP8266 do cartucho;
- **gravações na flash** que funcionam no aparelho, resistem à falta de energia e podem passar de
  uma versão do jogo para a outra;
- rotinas de som na RAM, para o som não atrasar com a rede ativa.

Só o firmware mudou. A ferramenta `yamanooto.exe` deste repositório ainda embute o firmware
original; para usar este, monte o UF2 com `dist/yamanooto.bin`, como faz `../rom_teste/montar.py`.

Testado num Panasonic FS-A1ST, em Z80 e R800. Outros MSX só em simulação.

## Compilar

Pico SDK 2.3.1 e GCC 15.2.1, em `~/.pico-sdk`:

```
export PICO_SDK_PATH=~/.pico-sdk/sdk/2.3.1 PICO_TOOLCHAIN_PATH=~/.pico-sdk/toolchain/15_2_Rel1
cmake -S . -B build && make -C build
```

## Rede

O módulo WiFi precisa já estar configurado (SSID e senha), com o firmware UNAPI para ESP8266. Este
firmware não tem BIOS UNAPI: o MSX só enxerga as duas portas.

| Porta | Leitura | Escrita |
|---|---|---|
| `0x5C` | estado | comando |
| `0x5D` | dados recebidos | dados a enviar |

O byte logo depois do tamanho da ROM, no registro de configuração, troca a porta base (par);
0 é `0x5C` e `0xFF` desliga as portas.

| Bit do estado | Significado |
|---|---|
| 0 | há byte para ler |
| 1 | cabe um byte no pacote a enviar |
| 2 | conectado a um par |
| 3 | WiFi pronto, com IP |
| 4 | houve erro (ler apaga) |
| 5 | comando em andamento |

| Comando | Efeito |
|---|---|
| 1 | identificar: responde `P`, `V`, `N` e a versão da interface (2) |
| 2 | jogar fora os pacotes nas duas direções |
| 3 | diagnóstico: 1 byte, bit 0 = /BUSDIR funciona |
| 4 | conectar; antes, escrever 8 bytes: IP (4), porta do par (2) e porta local (2), byte baixo primeiro. IP 255.255.255.255 procura na rede local |
| 5 | enviar o que foi escrito em `0x5D`, como um pacote de 1 a 255 bytes |
| 6 | desconectar |
| 7 | eco local, sem rede (teste) |
| 8 | medidas: 17 bytes, ver `rede_medidas()` |
| 9 | relógio em microssegundos: 4 bytes |
| 10 | estado da flash e da PSRAM: 16 bytes, ver `flash_diag` |
| 11 | versão do firmware: 2 bytes |

Depois dos comandos 2, 4, 6 e 7, espere o bit 5 voltar a 0. Cada pacote recebido vem com o tamanho no
primeiro byte. É UDP: o jogo precisa tolerar perda. `../rom_teste/teste_rede.c` é um exemplo completo.

Na rede local, a 60 pacotes por segundo, a ida e volta mediana ficou entre 6 e 8 ms, e 99% abaixo
de cerca de 60 ms.

## Gravações na flash

Os comandos são os da S29GL064N do Yamanooto (`ENAR.WREN`), por byte ou em blocos de 32.

- Os bytes de uma página de 256 são reunidos e viram um registro no diário, 20 ms depois do último.
- Cada registro para o MSX por cerca de 1 ms. Muitos seguidos podem atrasar o som.
- O código que grava deve rodar da RAM: numa flash real, a ROM não pode ser lida enquanto grava.
- O diário tem duas metades de 2 MiB, trocadas só quando a nova está completa. Cabe cerca de 1 MiB
  de páginas alteradas.
- Com o bit `0x40` do tipo, no registro de configuração, as gravações ficam ligadas ao **nome** da
  ROM, e continuam valendo numa versão nova. Sem ele, valem só para o mesmo conteúdo, como na v1.20.
- Dois jogos podem conviver; um terceiro ocupa o espaço do mais antigo.

O diário da v1.20 não é aproveitado.

## Testes

No PC, sem o cartucho:

```
python3 testes/teste_flash.py          # gravações, com cortes de energia simulados
python3 testes/simular_pio.py          # programas do barramento
gcc testes/teste_esp.c -o /tmp/te && /tmp/te
gcc -pthread testes/teste_rede.c -o /tmp/tr && /tmp/tr
python3 ../rom_teste/montar.py --sdcc PASTA_DO_SDCC --pc 192.0.2.16
python3 testes/simular_rom.py          # precisa do pacote Python z80
python3 testes/simular_blocos.py       # blocos parciais, com o código real da flash (z80)
python3 testes/gravar_openmsx.py       # precisa do openMSX
```

No MSX: grave os UF2 de `../rom_teste/out/`. `teste_rede` e `teste_gravar` precisam do
`eco_pc.py` rodando num PC da mesma rede, e do IP dele em `--pc`.

## Versões

- **1.1:** gravação em bloco (comando `0x25`) que não começa num múltiplo de 32 ia para o lugar
  errado, como na v1.20 oficial. `../rom_teste/teste_blocos.c` confere isso no MSX.
- **1.0:** primeira versão.

## Licença

A mesma do MSX PicoVerse: Creative Commons BY-NC-SA 4.0. Firmware original de Cristiano Goncalves.
