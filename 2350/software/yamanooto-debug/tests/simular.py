#!/usr/bin/env python3
"""Testa o firmware (dbg.h + monitor) e o cliente do PC contra um Z80 emulado.
Uso: .venv/bin/python tests/simular.py"""
import random
import subprocess
import sys
import tempfile
import z80

from msx_sim import MSX, Direto, montar_jogo
import alvo
from alvo import Erro
from placa import Placa
from z80dis import desmontar

alvo.time.sleep = lambda s: None         # no simulador, o tempo só anda com os pedidos
ROM, SIM = montar_jogo()
REGS = "pc sp af bc de hl ix iy alt_af alt_bc alt_de alt_hl".split()
NOMES = "PC SP AF BC DE HL IX IY AF' BC' DE' HL'".split()


def ligar(pasta, semente=0, taxa=0.0, frio=True):
    x = MSX(ROM, SIM, pasta, semente, frio)
    return x, Placa(lambda: Direto(x, taxa))


def ate_o_fim(x, taxa=0.0, maximo=400000):
    for _ in range(maximo):
        x.andar(1, taxa)
        if x.acabou():
            return bytes(x.m.memory[0xC000:0xC004]), bytes(x.m.memory[0xC100:0xC210])
    raise AssertionError(f"não acabou: pc={x.m.pc:04X} estado={x.lib.estado()}")


def desmontador():
    n = 0
    for pre in (b"", b"\xCB", b"\xED", b"\xDD", b"\xFD", b"\xDD\xCB\x05", b"\xFD\xCB\x05"):
        for op in range(256):
            m = (pre + bytes([op, 0x12, 0x34, 0x56]))[:5]
            if pre in (b"\xDD", b"\xFD") and op in (0xDD, 0xFD, 0xED) or pre == b"" and op in (0xDD, 0xFD, 0xED, 0xCB):
                continue
            tam = desmontar(0x4000, m)[1]
            # Tamanho real: onde o Z80 emulado busca a instrução seguinte, sem desvios
            k = z80.Z80Machine()
            k.set_memory_block(0x4000, m)
            k.pc, k.sp, k.bc = 0x4000, 0x8000, 1 if pre == b"\xED" and op & 3 < 2 else 0x0101
            k.set_input_callback(lambda p: 0)
            tipo = desmontar(0x4000, m)[2]
            if tipo:
                espera = {"jp(rr)": 1 + len(pre), "ret": 1 + len(pre), "halt": 1 + len(pre)}.get(tipo)
                if tipo in ("jp", "call", "djnz"):
                    espera = len(pre) + (1 if op & 0xC7 == 0xC7 else 2 if op < 0x40 else 3)
                assert tam == espera, (m.hex(), tam)
            else:
                k.ticks_to_stop = 1
                k.run()
                if pre[:1] in (b"\xDD", b"\xFD") and k.pc == 0x4001:   # o prefixo é um passo à parte
                    k.ticks_to_stop = 1
                    k.run()
                assert k.pc - 0x4000 == tam, (m.hex(), desmontar(0x4000, m), hex(k.pc))
            n += 1
    print(f"desmontador: {n} instruções com o tamanho certo")


def sem_depurador(pasta):
    x, _ = ligar(pasta)
    r = ate_o_fim(x)
    for s in range(3):
        y, _ = ligar(pasta, s)
        assert ate_o_fim(y, 0.02)[0] == r[0], "o próprio jogo de teste depende das interrupções"
    return r


def transparencia(pasta, parte=0, partes=1):
    """Para em pontos sorteados, com e sem interrupções: o jogo tem de acabar igual, e os
    registradores lidos têm de ser os do Z80 no instante da parada."""
    pontos = [SIM[n] for n in ("laco", "p1", "p2", "pd1", "pd2", "pd3", "pd4", "pj", "pl", "sub1", "isr", "banco")]
    certo = sem_depurador(pasta)
    total = cortes = ints = 0
    for semente in range(parte, 60, partes):
        taxa = (0, 0.02, 0.3)[semente // partes % 3]
        x, p = ligar(pasta, semente, taxa)
        s = random.Random(semente)
        for a in s.sample(pontos, s.randint(1, 6)):
            p.por(a)
        n = 0
        while not x.acabou():
            e = p.estado()
            if e["parado"]:
                n += 1
                r = p.registradores()
                assert r["PC"] == e["pc"]
                if s.random() < 0.3:
                    p.mudar_registradores(r)
                    assert p.registradores() == r, "escrever os mesmos registradores mudou algo"
                if s.random() < 0.3:
                    p.ler(s.randrange(0, 0xFF00), s.randint(1, 256))
                p.soltar()
            else:
                x.andar(20, taxa)
        fim = bytes(x.m.memory[0xC000:0xC004]), bytes(x.m.memory[0xC100:0xC210])
        assert fim[0] == certo[0] and fim[1] == certo[1], (semente, taxa, n, fim[0].hex(), certo[0].hex())
        assert x.lib.dados() == 0 and n > 5, (semente, n)
        total, cortes, ints = total + n, cortes + x.lib.cortes(), ints + x.ints
    assert cortes, "nenhuma interrupção caiu no meio de uma parada: o teste não cobriu isso"
    print(f"transparência {parte + 1}/{partes}: {total} paradas, {ints} interrupções, {cortes} delas no meio da parada")


def registradores(pasta):
    """Confere os registradores com uma segunda máquina, sem depurador, no mesmo ponto."""
    n = 0
    for nome in ("p1", "p2", "pd1", "pd3", "pd4", "sub1", "banco"):
        x, p = ligar(pasta)
        ref = Ref()
        p.por(SIM[nome])
        for _ in range(8):
            assert p.continuar()["parado"] if p.estado()["parado"] else p.esperar(2)["parado"]
            ref.ate(SIM[nome])
            r = p.registradores()
            lidos = [r[k] for k in NOMES]
            reais = [getattr(ref.m, k) for k in REGS]
            assert lidos == reais, (nome, list(zip(NOMES, map(hex, lidos), map(hex, reais))))
            assert r["IFF"] == int(ref.m.iff2), (nome, r["IFF"])
            n += 1
    print(f"registradores: {n} paradas iguais às de um Z80 sem depurador, com IFF")


class Ref:
    """O mesmo jogo num Z80 comum, com o mapper em Python."""

    def __init__(self):
        m = self.m = z80.Z80Machine()
        self.b = [0, 1, 2, 3]
        m.mark_addrs(0x4000, 0x8000, m.READ_MARK)
        m.mark_addrs(0x4000, 0x8000, m.WRITE_MARK)
        m.set_read_callback(lambda a: ROM[self.b[(a >> 13) - 2] * 8192 + (a & 8191)])
        m.set_write_callback(self.w)
        m.pc, m.sp = SIM["init"], 0xF000

    def w(self, a, v):
        if a & 0x1800 == 0x1000:
            self.b[(a >> 13) - 2] = v & 15

    def instrucao(self):
        antes = self.m.pc
        op = ROM[self.b[(antes >> 13) - 2] * 8192 + (antes & 8191)]
        while True:
            self.m.ticks_to_stop = 1
            self.m.run()
            if self.m.pc == antes + 1 and op in (0xDD, 0xFD):
                continue                            # o prefixo é um passo à parte
            if self.m.pc != antes or op != 0xED:    # LDIR repete no mesmo PC
                return

    def ate(self, a):
        while True:
            self.m.ticks_to_stop = 1
            self.m.run()
            if self.m.pc == a:
                return


def passos(pasta):
    x, p = ligar(pasta)
    ref = Ref()
    p.por(SIM["laco"])
    assert p.esperar(2)["parado"]
    ref.ate(SIM["laco"])
    p.tirar(SIM["laco"])
    for i in range(700):
        t, _ = p.seguintes()
        e = p.passo()
        ref.instrucao()
        assert e["parado"] and e["pc"] == ref.m.pc, (i, t, e, hex(ref.m.pc))
        r = p.registradores()
        assert [r[k] for k in NOMES] == [getattr(ref.m, k) for k in REGS], (i, t)
    assert p.breakpoints() == []
    # Por cima de um CALL
    p.por(0x9000, 4)
    assert p.continuar()["pc"] == 0x9000 and p.bancos()[2] == 4
    p.tirar(0x9000, 4)
    print("passo a passo: 700 instruções iguais às do Z80 sem depurador")


def memoria(pasta):
    x, p = ligar(pasta)
    try:
        p.ler(0xC000, 1)
        raise AssertionError("leu com o programa rodando")
    except Erro as e:
        assert "rodando" in str(e)
    p.por(SIM["p1"])
    assert p.esperar(2)["parado"]
    d = bytes(range(256)) * 3
    p.escrever(0xD001, d)
    assert p.ler(0xD001, len(d)) == d and bytes(x.m.memory[0xD001:0xD001 + len(d)]) == d
    # Toda a ROM visível, com a janela do monitor e o próprio breakpoint
    rom = b"".join(ROM[b * 8192:(b + 1) * 8192] for b in p.bancos())
    assert p.ler(0x4000, 0x8000) == rom
    p.saida(0x99, b"\x12\x34")
    assert x.portas[0x99] == 0x34
    x.portas[0xA8] = 0xF4
    assert p.entrada(0xA8, 3) == b"\xF4" * 3
    r = p.registradores()
    r["DE"], r["AF'"] = 0xCAFE, 0x1200
    p.mudar_registradores(r)
    p.passo()
    assert x.m.de == 0 or p.registradores()["DE"] == 0xCAFE and p.registradores()["AF'"] == 0x1200
    for ruim in ("m 7C10 00", "m 7BFF 0000", "M C000 0", "M C000 101", "m C000 0", "m C000 zz", "Z", "W 8000 " + "00" * 24,
                 "B 3FFF", "B BFFE", "B 7FFE", "D 5000", "m C000 " + "00" * 257, "m C000 " + "00" * 400):
        assert p.s.pedir(ruim).startswith("-"), ruim
    assert p.ler(0x7C00, 4) == rom[0x3C00:0x3C04]
    for i in range(31):
        p.por(0x5000 + i)
    try:
        p.por(0x6000)
        raise AssertionError("aceitou o 33o")
    except Erro as e:
        assert "32" in str(e)
    print("memória, portas e registradores: leitura e escrita certas; pedidos ruins recusados")


def bancos(pasta):
    x, p = ligar(pasta)
    p.por(0x9000, 5)
    for i in range(6):
        e = p.continuar() if p.estado()["parado"] else p.esperar(2)
        assert e["parado"] and p.bancos()[2] == 5, i
        assert p.ler(0x9004, 2) == b"\x07\x09"
    p.por(0x9000, 4)
    v = [p.continuar() and p.bancos()[2] for _ in range(6)]
    assert v == [4, 5] * 3, v
    p.tirar(0x9000, 5)
    assert [p.continuar() and p.bancos()[2] for _ in range(4)] == [4] * 4
    print("bancos: o mesmo endereço, separado por banco")


def dado_no_breakpoint(pasta):
    """Breakpoint sobre dados: não para nem trava, e o PC fica sabendo."""
    for desl in (0, 1, 6, 15):
        x, p = ligar(pasta)
        p.por(SIM["tabela"] + desl)
        x.andar(3000)
        e = p.estado()
        assert not e["parado"] and e["leituras_de_dado_em_breakpoint"] + e["sequencias_cortadas"] > 0, (desl, e)
        ate_o_fim(x)
    print("dado lido num breakpoint: não trava, e é contado")


def reset(pasta):
    for vez in range(3):
        x, p = ligar(pasta, frio=vez == 0)
        p.por(SIM["init"])
        p.por(SIM["banco"], 5)
        p.armar()
        x, p = ligar(pasta, frio=False)             # reset armado
        assert p.esperar(1)["pc"] == SIM["init"]
        assert p.breakpoints() == [(SIM["init"], None), (SIM["banco"], 5)]
        assert p.continuar()["pc"] == SIM["banco"] and p.bancos()[2] == 5
        x, p = ligar(pasta, frio=False)             # o seguinte já não para
        x.andar(300)
        assert p.breakpoints() == [] and not p.estado()["parado"]
    for _ in range(256 - 3):
        p.armar()
    try:
        p.armar()
        raise AssertionError("gravou além da área")
    except Erro as e:
        assert "regrave" in str(e)
    print("reset: a lista armada vale uma vez; área cheia é acusada")


def r800(pasta):
    """Com leituras repetidas, cada "continuar" anda, e o jogo termina igual."""
    for vez in range(3):
        x, p = ligar(pasta, semente=vez)
        x.dobra = 0.2
        pontos = [SIM[n] for n in ("p1", "p2", "pd1", "sub1", "banco")]
        for a in pontos:
            p.por(a)
        p.por(SIM["fim"])
        e, seq = p.esperar(1), []
        while e["pc"] != SIM["fim"]:
            seq.append(e["pc"])
            e = p.continuar()
        y, q = ligar(pasta)
        for a in pontos:
            q.por(a)
        q.por(SIM["fim"])
        e, ref = q.esperar(1), []
        while e["pc"] != SIM["fim"]:
            ref.append(e["pc"])
            e = q.continuar()
        assert seq == ref, f"{len(seq)} paradas com releitura, {len(ref)} sem"
        assert x.lib.dados() == 0 and x.dobradas > 100, (x.lib.dados(), x.dobradas)
    dobradas = x.dobradas
    # RAM: INC BC / CALL ret_do_cartucho / JR: a placa só vê leituras seguidas do mesmo RET
    x, p = ligar(pasta)
    ret = 0x4000 + ROM.index(0xC9, 0x10)
    p.por(ret)
    x.m.set_memory_block(0xD000, bytes([0x03, 0xCD, ret & 0xFF, ret >> 8, 0x18, 0xFA]))
    x.m.pc = 0xD000
    x.m.bc = 0
    e = p.esperar(1)
    for n in range(1, 50):
        assert e["pc"] == ret and p.registradores()["BC"] == n, (n, e, p.registradores()["BC"])
        e = p.continuar()
    print(f"R800: {len(seq)} paradas, nenhuma repetida, com {dobradas} leituras dobradas")


PARTES = 6
CENARIOS = {f.__name__: f for f in (registradores, passos, memoria, bancos, dado_no_breakpoint, reset, r800)}
CENARIOS["desmontador"] = lambda pasta: desmontador()
for _i in range(PARTES):
    CENARIOS[f"transparencia{_i}"] = lambda pasta, i=_i: transparencia(pasta, i, PARTES)


def main():
    if len(sys.argv) > 1:
        with tempfile.TemporaryDirectory() as t:
            for n in sys.argv[1:]:
                CENARIOS[n](t)
        return 0
    ps = {n: subprocess.Popen([sys.executable, __file__, n]) for n in CENARIOS}
    falhas = [n for n, p in ps.items() if p.wait()]
    print("FALHOU: " + ", ".join(falhas) if falhas else "tudo certo")
    return bool(falhas)


if __name__ == "__main__":
    sys.exit(main())
