; "Jogo" de teste: mistura registradores, flags, pilha, bancos e trechos com DI, e
; acumula tudo numa assinatura na RAM. Qualquer efeito do depurador a muda.
        .module jogo
        .area _J (ABS)
ASSIN   = 0xC000
VOLTAS  = 0xC002
        .org 0x4000
        .db 0x41,0x42
        .dw init,0,0,0,0,0,0
; Rotina chamada pela interrupção, também no cartucho
isr::   push af
        push hl
        ld hl,(0xC010)
        inc hl
        ld (0xC010),hl
        pop hl
        pop af
        ret
init::  di
        ld sp,#0xF000
        in a,(0xA8)             ; página 2 no mesmo slot da página 1
        ld b,a
        and #0x0C
        rlca
        rlca
        ld c,a
        ld a,b
        and #0xCF
        or c
        out (0xA8),a
        ld bc,#0
        ld a,#2
        ld (0x9000),a
        ld a,#3
        ld (0xB000),a
        ld hl,#0
        ld (ASSIN),hl
        ld (VOLTAS),hl
        ld (0xC010),hl
        ld de,#0x1234
        exx
        ld bc,#0x55AA
        ld de,#0x0102
        ld hl,#0xBEEF
        exx
        ex af,af'
        ld a,#0x77
        or a                    ; flags definidas, para comparar com outra máquina
        scf
        ex af,af'
        or a
        ld ix,#0x1111
        ld iy,#0x2222
        ei
laco::  ld hl,(ASSIN)
        add hl,de
        rlc d
        rl e
        push af
        pop bc
        add hl,bc
        ld (ASSIN),hl
        daa
p1::    adc a,l
        push de
        ex (sp),hl
        exx
        pop de
        add hl,de
        inc bc
        exx
p2::    ex af,af'
        sbc a,h
        ex af,af'
        add ix,de
        push ix
        pop bc
        ld a,c
        xor b
        call sub1
; Pilha como ponteiro de dados, com DI: os bytes abaixo do SP importam
        di
        ld (0xC020),sp
        ld sp,#tabela+2
pd1::   pop bc
        add hl,bc
pd2::   pop bc
        ld sp,#0xC108
        push bc
        push hl
pd3::   push de
        ld sp,#0xC106
pd4::   nop                     ; aqui abaixo do SP há dados vivos
        ld sp,#0xC102
        pop bc
        add hl,bc
        ld sp,(0xC020)
        ei
        ld (ASSIN),hl
        ld a,#4                 ; troca de banco
        ld (0x9000),a
        call banco
        ld a,#5
        ld (0x9000),a
        call banco
        ld b,#5
pj::    djnz pj
        ld hl,#tabela
        ld de,#0xC200
        ld bc,#16
pl::    ldir
        ld hl,(0xC20A)
        ld de,(ASSIN)
        add hl,de
        ld (ASSIN),hl
        ex de,hl
        ld hl,(VOLTAS)
        inc hl
        ld (VOLTAS),hl
        ld a,l
        cp #40
        jp nz,laco
fim::   di
        halt                    ; a versão de validação troca por NOP e recomeça
        jp init
sub1::  add a,#0x37
        ret pe
        rrca
        ret
tabela:: .dw 0x1357,0x2468,0x369C,0x55AA,0xF00F,0x8001,0x7FFE,0xC3C3
        .org 0x9000             ; banco 4 e 5, montados por simular.py
banco:: ld hl,(ASSIN)
        ld bc,#0x4141
        add hl,bc
        ld (ASSIN),hl
        ret
