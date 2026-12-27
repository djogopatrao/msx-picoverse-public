; Monitor do depurador: roda no Z80, servido pelo Pico sobre a janela do cartucho.
; gerar_monitor.py monta duas cópias, com BASE = 0x7C00 (página 1) e 0xBC00 (página 2).
; Não usa RAM do MSX: variáveis e pilha ficam na memória do Pico, na mesma janela.
;
; Entrada: por um JP servido no lugar da instrução do breakpoint, ainda com as
; interrupções como estavam. Até o DI, uma interrupção pode acontecer entre duas
; instruções; por isso a pilha continua sendo a do jogo.
        .module monitor
        .area   _MON (ABS)

CMD     = BASE + 0x180          ; ordem do Pico; volta a 0 ao ser lida
STATUS  = BASE + 0x181          ; 1 = parou, 2 = ordem cumprida
P_ADDR  = BASE + 0x182
P_LEN   = BASE + 0x184
P_PORT  = BASE + 0x186
S_BELOW = BASE + 0x188          ; o que havia logo abaixo do SP
S_AF    = BASE + 0x190          ; daqui até STK_TOP: registradores
S_HL    = BASE + 0x192
S_SP    = BASE + 0x194
STK_LOW = BASE + 0x196          ; HL' DE' BC' AF' IY IX DE BC (IFF, I)
STK_TOP = BASE + 0x1A8
BUF     = BASE + 0x200

        .org    BASE
        ld      (S_HL), hl
        dec     sp              ; guarda os 2 bytes abaixo do SP, que o PUSH vai
        dec     sp              ; estragar: com DI, o jogo pode usar SP como ponteiro
        pop     hl
        ld      (S_BELOW), hl
        push    af
        ld      a, i            ; P/V = IFF2
        jp      pe, entra
        ld      a, i            ; o Z80 NMOS erra se uma interrupção chega bem aqui
entra:  di                      ; o Pico reconhece este endereço (MON_DI)
        ld      (S_SP), sp
        ld      sp, #STK_TOP
        push    af
        push    bc
        push    de
        push    ix
        push    iy
        exx
        ex      af, af'
        push    af
        push    bc
        push    de
        push    hl
        exx
        ld      hl, (S_SP)
        ld      e, (hl)
        inc     hl
        ld      d, (hl)
        inc     hl
        ld      (S_SP), hl
        ld      (S_AF), de
        ld      bc, (S_BELOW)
        dec     hl
        ld      (hl), b
        dec     hl
        ld      (hl), c
        ld      a, #1
        jr      avisa
feito:  ld      a, #2
avisa:  ld      (STATUS), a
espera: ld      a, (CMD)
        or      a
        jr      z, espera
        dec     a
        jr      z, le
        dec     a
        jr      z, escreve
        dec     a
        jr      z, entrada
        dec     a
        jr      z, saida

        ld      sp, #STK_LOW    ; 5: continuar
        pop     hl
        pop     de
        pop     bc
        pop     af
        ex      af, af'
        exx
        pop     iy
        pop     ix
        pop     de
        pop     bc
        ld      sp, #S_AF
        jp      volta

le:     ld      hl, (P_ADDR)
        ld      de, #BUF
        ld      bc, (P_LEN)
        ldir
        jr      feito
escreve:
        ld      de, (P_ADDR)
        ld      hl, #BUF
        ld      bc, (P_LEN)
        ldir
        jr      feito
; Portas: P_LEN de 1 a 256; mais de 29 ciclos por byte, para o VDP do MSX1
entrada:
        ld      bc, (P_PORT)
        ld      de, (P_LEN)
        ld      hl, #BUF
1$:     in      a, (c)
        ld      (hl), a
        inc     hl
        dec     e
        jr      nz, 1$
        jr      feito
saida:  ld      bc, (P_PORT)
        ld      de, (P_LEN)
        ld      hl, #BUF
2$:     ld      a, (hl)
        out     (c), a
        inc     hl
        dec     e
        jr      nz, 2$
        jr      feito
fim:
        .org    BASE + 0x170
volta:  pop     af
        ld      hl, (S_HL)
        ld      sp, (S_SP)
        nop                     ; o Pico troca por EI, se for o caso
        jp      0               ; e põe aqui o PC
