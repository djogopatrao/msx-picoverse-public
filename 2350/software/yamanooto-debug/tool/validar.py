#!/usr/bin/env python3
"""Valida o depurador num MSX real, sem o Claude: roda no computador ligado à placa e grava um relatório.
Precisa do UF2 de validação na placa. Uso: python3 validar.py [--serial PORTA] [--sem-reset]"""
import argparse
import json
import platform
import random
import statistics
import sys
import time
from datetime import datetime
from pathlib import Path

from alvo import Erro
from placa import Placa, abrir_canal

AQUI = Path(__file__).resolve().parent
linhas, falhas = [], 0


def diz(t=""):
    print(t, flush=True)
    linhas.append(t)


class Falha(Exception):
    pass


def confere(certo, texto):
    if not certo:
        raise Falha(texto)


class Prova:
    def __init__(self, p, e, rom, reset):
        self.p, self.e, self.rom, self.reset, self.s = p, e, rom, reset, e["simbolos"]

    def limpar(self):
        for a, b in self.p.breakpoints():
            self.p.tirar(a, b)

    def ate(self, nome, segundos=10):
        """Solta (se parado) e para no símbolo, sem outros breakpoints."""
        a = self.s[nome]
        self.limpar()
        self.p.por(a)
        e = self.p.continuar(segundos) if self.p.estado()["parado"] else self.p.esperar(segundos)
        self.p.tirar(a)
        confere(e["parado"], f"não parou em {nome} ({a:04X}h) em {segundos} s; contadores: {e}")
        confere(e["pc"] == a, f"parou em {e['pc']:04X}h em vez de {a:04X}h")

    def regs(self, esperado, onde):
        r = self.p.registradores()
        d = [f"{n}={r[n]:04X}, esperado {v:04X}" for n, v in esperado.items() if r[n] != v]
        confere(not d, f"{onde}: " + "; ".join(d))

    # --- provas, em ordem
    def ligacao(self):
        """conversa pela USB"""
        t = []
        for _ in range(300):
            i = time.perf_counter()
            self.p.estado()
            t.append((time.perf_counter() - i) * 1000)
        return f"ida e volta em ms: mediana {statistics.median(t):.2f}, máxima {max(t):.2f}"

    def parada(self):
        """parar num breakpoint"""
        self.ate("laco")

    def maquina(self):
        """dados da máquina"""
        b = self.p.ler(0x2B, 3)
        return (f"MSX {('1', '2', '2+', 'turbo R')[b[2]] if b[2] < 4 else b[2]}, bytes 2Bh-2Dh {b.hex(' ')}, "
                f"porta A8h {self.p.entrada(0xA8).hex()}, bancos {self.p.bancos()}")

    def reset_msx(self):
        """parar no INIT depois de um reset"""
        if not self.reset:
            return "pulado (--sem-reset)"
        self.limpar()
        self.p.por(self.s["init"])
        self.p.armar()
        print("\n>>> APERTE O RESET DO MSX (não desligue). Espero até 90 s.", flush=True)
        fim, e = time.monotonic() + 90, None
        while time.monotonic() < fim:
            try:                        # o Pico reinicia junto: a USB cai e volta
                e = self.p.estado()
                if e["pc"] == self.s["init"]:
                    return "parou no INIT depois do reset"
                if not e["parado"] and not self.p.breakpoints():
                    raise Falha("depois do reset, a lista gravada não foi usada")
            except Erro:
                pass
            time.sleep(0.2)
        raise Falha(f"não parou no INIT; último estado: {e}")

    def registradores(self):
        """registradores em cada ponto, contra o Z80 emulado"""
        n = 0
        for nome, lista in self.e["pontos"].items():
            self.ate("init")
            self.p.por(self.s[nome])
            for i, r in enumerate(lista):
                e = self.p.continuar(5)
                confere(e["parado"], f"{nome}, vez {i + 1}: não parou")
                self.regs(r, f"{nome}, vez {i + 1}")
                n += 1
        return f"{n} paradas iguais"

    def passos(self):
        """passo a passo, contra o Z80 emulado"""
        self.ate("init")
        self.ate("p1")
        i = time.monotonic()
        for k, r in enumerate(self.e["passos"]):
            t, _ = self.p.seguintes()
            confere(self.p.passo()["parado"], f"passo {k + 1} ({t}): não parou")
            self.regs(r, f"passo {k + 1} ({t})")
        n = len(self.e["passos"])
        return f"{n} instruções, {(time.monotonic() - i) * 1000 / n:.1f} ms cada"

    def memoria(self):
        """leitura e escrita da memória"""
        self.ate("p1")
        s = random.Random(1)
        d = bytes(s.randrange(256) for _ in range(4096))
        i = time.monotonic()
        self.p.escrever(0xD001, d)
        m = time.monotonic()
        v = self.p.ler(0xD001, len(d))
        f = time.monotonic()
        ruins = [k for k in range(len(d)) if v[k] != d[k]]
        confere(not ruins, f"RAM: {len(ruins)} bytes errados, o primeiro em {0xD001 + ruins[0]:04X}h" if ruins else "")
        rom = b"".join(self.rom[b * 8192:(b + 1) * 8192] for b in self.p.bancos())
        v = self.p.ler(0x4000, 0x8000)
        ruins = [k for k in range(len(rom)) if v[k] != rom[k]]
        confere(not ruins, f"ROM: {len(ruins)} bytes errados, o primeiro em {0x4000 + ruins[0]:04X}h" if ruins else "")
        return f"4 KB de RAM e 32 KB de ROM certos; escrita {4 / (m - i):.0f} KB/s, leitura {4 / (f - m):.0f} KB/s"

    def fim_certo(self, como):
        self.ate("fim", 20)
        for a, d in self.e["fim"]:
            v = self.p.ler(a, len(d) // 2).hex()
            confere(v == d, f"{como}: em {a:04X}h há {v}, esperado {d}")

    def livre(self):
        """o jogo de teste sem paradas"""
        for _ in range(3):
            self.ate("init")
            self.fim_certo("sem paradas")
        return "resultado certo 3 vezes"

    def transparencia(self):
        """o jogo de teste com muitas paradas"""
        n, s = 0, random.Random(2)
        antes = self.p.estado()
        for volta in range(6):
            self.ate("init")
            fim = self.s["fim"]
            for nome in s.sample([*self.e["pontos"], "pj", "pl"], 3) + ["fim"]:
                self.p.por(self.s[nome])
            while True:
                e = self.p.continuar(5)
                confere(e["parado"], f"rodada {volta + 1}: perdi o programa depois de {n} paradas")
                if e["pc"] == fim:
                    break
                n += 1
                if s.random() < 0.2:
                    self.p.mudar_registradores(self.p.registradores())
            for a, d in self.e["fim"]:
                v = self.p.ler(a, len(d) // 2).hex()
                confere(v == d, f"rodada {volta + 1}, {n} paradas: em {a:04X}h há {v}, esperado {d}")
        e = self.p.estado()
        k = "leituras_de_dado_em_breakpoint"
        confere(e[k] == antes[k], f"{e[k] - antes[k]} leituras de dado num breakpoint, onde não há dados")
        return f"{n} paradas sem alterar o resultado; {e['sequencias_cortadas']} sequências cortadas por interrupção"


def main():
    global falhas
    a = argparse.ArgumentParser(description=__doc__)
    a.add_argument("--serial")
    a.add_argument("--sem-reset", action="store_true")
    a.add_argument("--saida", type=Path)
    a = a.parse_args()
    p = Placa(lambda: abrir_canal(a.serial))
    x = Prova(p, json.loads((AQUI / "esperado.json").read_text()), (AQUI / "validacao.rom").read_bytes(), not a.sem_reset)
    diz(f"Validação do depurador, {datetime.now():%Y-%m-%d %H:%M}, {platform.system()} {platform.machine()}")
    for f in (x.ligacao, x.parada, x.maquina, x.reset_msx, x.registradores, x.passos, x.memoria, x.livre, x.transparencia):
        i = time.monotonic()
        try:
            r = f() or "certo"
            ok = "OK    "
        except (Falha, Erro) as e:
            falhas += 1
            r, ok = str(e), "FALHOU"
        diz(f"{ok} {f.__doc__}: {r} [{time.monotonic() - i:.1f} s]")
        if ok == "FALHOU" and f in (x.ligacao, x.parada):
            diz("Sem isso, o resto não tem como ser testado.")
            break
    try:
        diz(f"Contadores: {p.estado()}")
        x.limpar()                      # não deixar o MSX preso num breakpoint
        if p.estado()["parado"]:
            p.soltar()
    except Erro as e:
        diz(f"No fim: {e}")
    p.fechar()
    diz("TUDO CERTO" if not falhas else f"{falhas} prova(s) falharam")
    s = a.saida or Path.cwd() / f"resultado_{datetime.now():%Y-%m-%d_%H%M%S}.txt"
    s.write_text("\n".join(linhas) + "\n", encoding="utf-8")
    print(f"\nRelatório: {s}")
    return bool(falhas)


if __name__ == "__main__":
    sys.exit(main())
