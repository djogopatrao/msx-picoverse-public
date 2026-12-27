#!/usr/bin/env python3
"""Simula os programas de msx_bus.pio contra ciclos de barramento do Z80.

Confere, com fases, velocidades e atrasos de CPU variados:
  - leitura de memória e das portas de rede entregam o byte certo a tempo;
  - nada é acionado (/WAIT, dados, /BUSDIR) em leituras de outros dispositivos;
  - as escritas nas portas de rede são capturadas uma vez, com o dado certo, e
    as das outras portas são ignoradas.
É um modelo simplificado: não cobre atrasos elétricos da placa.
Uso: python3 simular_pio.py [caminho do pioasm]
"""
import json
import os
import random
import subprocess
import sys
from pathlib import Path

PIO = Path(__file__).resolve().parents[1] / "msx_bus.pio"
PIOASM = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser(
    "~/.pico-sdk/tools/2.3.1/pioasm/pioasm")
MHZ = 210
RD, WR, IORQ, SLTSL, WAIT, BUSDIR = 24, 25, 26, 27, 28, 37
M32 = 0xFFFFFFFF


class SM:
    def __init__(self, prog, mundo, jmp_pin, in_base=0, side=None, setp=None, tx=(), join=False):
        self.p = [int(i["hex"], 16) for i in prog["instructions"]]
        self.wrap, self.alvo = prog["wrap"], prog["wrapTarget"]
        self.sbits = (prog["sideset"] or {"size": 0})["size"]
        self.w, self.jp, self.ib, self.side, self.setp = mundo, jmp_pin, in_base, side, setp
        self.pc = self.x = self.y = self.isr = self.osr = self.delay = 0
        self.tx, self.rx, self.cap = list(tx), [], 8 if join else 4

    def passo(self):
        if self.delay:
            self.delay -= 1
            return
        i = self.p[self.pc]
        op, ds, arg = i >> 13, (i >> 8) & 31, i & 255
        atraso = ds & ((1 << (5 - self.sbits)) - 1)
        if self.sbits:
            self.w.saida(self.side, ds >> (5 - self.sbits))
        pinos = self.w.vistos
        salto = None
        a, b = arg >> 5, arg & 31
        if op == 0:
            if a == 0: ok = True
            elif a == 1: ok = self.x == 0
            elif a == 2: ok = self.x != 0; self.x = (self.x - 1) & M32
            elif a == 5: ok = self.x != self.y
            elif a == 6: ok = pinos >> self.jp & 1
            else: raise NotImplementedError(hex(i))
            if ok: salto = b
        elif op == 1:
            pol, fonte = arg >> 7, (arg >> 5) & 3
            if fonte == 0: v = pinos >> b & 1
            elif fonte == 1: v = pinos >> (self.ib + b) & 1
            elif fonte == 2:
                v = self.w.irq
                if v and pol: self.w.irq = 0
            else: raise NotImplementedError(hex(i))
            if v != pol: return
        elif op == 2:
            assert a == 0
            n = b or 32
            self.isr = ((self.isr << n) | (pinos >> self.ib & ((1 << n) - 1))) & M32
        elif op == 3:
            n = b or 32
            v = self.osr & ((1 << n) - 1)
            self.osr >>= n
            if a == 0: self.w.dado = v
            elif a == 1: self.x = v
            elif a == 2: self.y = v
            elif a == 4: self.w.dir = v
            elif a != 3: raise NotImplementedError(hex(i))
        elif op == 4:
            if arg & 0x80:
                if not self.tx: return
                self.osr = self.tx.pop(0)
            else:
                if len(self.rx) >= self.cap: return
                self.rx.append(self.isr); self.isr = 0
        elif op == 5:
            v = {0: pinos >> self.ib, 1: self.x, 2: self.y, 3: 0, 6: self.isr, 7: self.osr}[arg & 7] & M32
            if a == 2: self.y = v           # nop = mov y, y
            elif a == 6: self.isr = v
            elif a == 7: self.osr = v
            elif a == 1: self.x = v
            else: raise NotImplementedError(hex(i))
        elif op == 6:
            assert arg == 0x0C, "só irq prev set 4"
            self.w.irq = 1
        elif op == 7:
            assert a == 4                   # set pindirs
            self.w.saida(("dir", self.setp), b)
        self.delay = atraso
        self.pc = salto if salto is not None else (self.alvo if self.pc == self.wrap else self.pc + 1)


class Mundo:
    """GPIO com 2 ciclos de sincronização, 3 PIOs e uma CPU com atraso."""

    def __init__(self, progs, porta, atraso_cpu):
        self.irq = self.dado = self.dir = 0
        self.wait = self.bd_val = 1
        self.bd_dir = 0
        self.ctl = {RD: 1, WR: 1, IORQ: 1, SLTSL: 1}
        self.end = 0
        self.barr = 0xFF
        self.hist = [self.pinos()] * 3
        self.vistos = self.hist[0]
        self.atraso, self.espera = atraso_cpu, None
        self.leitor = SM(progs["msx_read_responder"], self, SLTSL, 0, "wait", None, [porta])
        self.rede = SM(progs["msx_net_write_captor"], self, WR, 0, None, None, [porta])
        self.mem = SM(progs["msx_write_captor"], self, WR, join=True)
        self.bd = SM(progs["msx_busdir"], self, 0, RD, "bd", "bd")
        self.lidos = []
        self.usou = set()

    def saida(self, alvo, v):
        if alvo == "wait": self.wait = v
        elif alvo == "bd": self.bd_val = v
        else: self.bd_dir = v

    def pinos(self):
        v = self.end | self.barr << 16 | self.wait << WAIT
        for p, n in self.ctl.items(): v |= n << p
        return v

    def dado_no_barramento(self):
        return self.dado if self.dir == 0xFF else None

    def tique(self, n=1):
        for _ in range(n):
            self.hist = [self.pinos()] + self.hist[:2]
            self.vistos = self.hist[2]
            for sm in (self.leitor, self.mem, self.rede, self.bd): sm.passo()
            if self.leitor.rx and self.espera is None: self.espera = self.atraso()
            if self.espera is not None:
                if self.espera == 0:
                    a = self.leitor.rx.pop(0)
                    es = self.ctl[SLTSL]
                    a &= 0xFF if es else 0xFFFF
                    self.lidos.append((es, a))
                    self.leitor.tx.append(0xFF00 | resposta(es, a))
                    self.espera = None
                else: self.espera -= 1
            if not self.wait: self.usou.add("wait")
            if self.dir: self.usou.add("dados")
            if self.bd_dir and not self.bd_val: self.usou.add("busdir")


def resposta(es, a):
    return (a * 37 + (a >> 8) * 11 + es * 85 + 1) & 0xFF


def leitura(m, tipo, end, t, rnd):
    """Um ciclo de leitura; devolve o byte que o Z80 amostra. t = estado T em tiques."""
    m.end, m.usou = end, set()
    m.tique(rnd.randrange(t // 2, t))
    sel = {"mem": SLTSL, "es": IORQ, "outra_es": IORQ, "outra_mem": None}[tipo]
    # /RD e a seleção podem descer em qualquer ordem, com até 20 ns de diferença.
    d = rnd.randrange(-4, 5)
    if d < 0 and sel: m.ctl[sel] = 0; m.tique(-d); m.ctl[RD] = 0
    else:
        m.ctl[RD] = 0; m.tique(d)
        if sel: m.ctl[sel] = 0
    m.tique(t)                          # até a amostra do /WAIT
    esperas = 0
    while not m.wait:
        m.tique(t); esperas += 1
        assert esperas < 5000, "travou no /WAIT"
    m.tique(t // 2)
    lido, bd = m.dado_no_barramento(), bool(m.bd_dir and not m.bd_val)
    ordem = [RD, sel] if sel else [RD]
    rnd.shuffle(ordem)
    for p in ordem: m.ctl[p] = 1; m.tique(rnd.randrange(3))
    m.tique(20)
    assert m.dir == 0, "dados presos no barramento"
    assert not m.bd_dir, "/BUSDIR preso"
    m.tique(t // 3)
    return lido, bd


def escrita(m, tipo, end, dado, t, rnd):
    m.end, m.barr = end, dado
    m.tique(t // 2)
    sel = SLTSL if tipo == "mem" else IORQ
    m.ctl[sel] = 0; m.tique(rnd.randrange(4)); m.ctl[WR] = 0
    m.tique(int(t * 1.5))
    m.ctl[WR] = 1; m.tique(rnd.randrange(3)); m.ctl[sel] = 1
    m.tique(t // 2)
    m.barr = 0xFF


def main():
    js = json.loads(subprocess.run([PIOASM, "-o", "json", str(PIO)], check=True,
                                   capture_output=True, text=True).stdout)
    progs = {p["name"]: p for p in js["programs"]}
    n = {k: len(v["instructions"]) for k, v in progs.items()}
    pio0 = n["msx_read_responder"] + n["msx_write_captor"]
    pio1 = n["msx_io_write_captor"] + n["msx_net_write_captor"] + 8
    print(f"Instruções: PIO0 {pio0}/32, PIO1 {pio1}/32, PIO2 {n['msx_busdir']}/32")
    assert pio0 <= 32 and pio1 <= 32

    total = {}
    for mhz in (3.58, 5.37, 7.16):
        t = round(MHZ / mhz)
        for semente in range(6):
            rnd = random.Random(semente)
            m = Mundo(progs, 0x5C >> 1, lambda: rnd.choice((15, 60, 120, 250, 2000)))
            m.tique(50)
            for _ in range(500):
                tipo = rnd.choice(("mem", "mem", "es", "outra_es", "outra_mem", "w_rede", "w_outra", "w_mem"))
                total[tipo] = total.get(tipo, 0) + 1
                antes = len(m.lidos)
                if tipo in ("mem", "es"):
                    # Mesmo byte baixo da porta também na memória, para testar a separação.
                    a = rnd.choice((rnd.randrange(65536), 0x4000 | rnd.choice((0x5C, 0x5D))))
                    if tipo == "es": a = rnd.randrange(256) << 8 | rnd.choice((0x5C, 0x5D))
                    lido, bd = leitura(m, tipo, a, t, rnd)
                    es = tipo == "es"
                    assert lido == resposta(es, a & 0xFF if es else a), (tipo, hex(a), lido)
                    assert bd == es, "/BUSDIR errado"
                    assert len(m.lidos) == antes + 1
                elif tipo.startswith("outra"):
                    a = rnd.randrange(65536)
                    if tipo == "outra_es" and a & 0xFE == 0x5C: a ^= rnd.choice((2, 4, 0x10, 0x80))
                    lido, bd = leitura(m, tipo, a, t, rnd)
                    assert lido is None and not bd and not m.usou and len(m.lidos) == antes, (tipo, hex(a), m.usou)
                else:
                    a, d = rnd.randrange(65536), rnd.randrange(256)
                    if tipo == "w_rede": a = a & 0xFF00 | rnd.choice((0x5C, 0x5D))
                    elif a & 0xFE == 0x5C: a ^= 0x40
                    escrita(m, "mem" if tipo == "w_mem" else "es", a, d, t, rnd)
                    esperado = [d << 16 | a]
                    r = [v & 0xFFFFFF for v in m.rede.rx]; w = [v & 0xFFFFFF for v in m.mem.rx]
                    assert r == (esperado if tipo == "w_rede" else []), (tipo, hex(a), r)
                    assert w == (esperado if tipo == "w_mem" else []), (tipo, hex(a), w)
                    m.rede.rx.clear(); m.mem.rx.clear()

        # Portas desligadas: nem a leitura nem a escrita reagem.
        m = Mundo(progs, M32, lambda: 10); m.tique(50)
        rnd = random.Random(9)
        for a in range(256):
            lido, _ = leitura(m, "es", a, t, rnd)
            escrita(m, "es", a, 1, t, rnd)
            assert lido is None and not m.usou and not m.rede.rx
    print("Ciclos conferidos:", dict(sorted(total.items())))
    print("PIO: tudo certo")


if __name__ == "__main__":
    main()
