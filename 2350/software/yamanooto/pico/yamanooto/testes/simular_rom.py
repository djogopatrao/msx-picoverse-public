#!/usr/bin/env python3
"""Roda as ROMs de teste num Z80 emulado, ligadas ao rede.h e ao esp.h reais e ao
módulo WiFi simulado (modulo_sim.h). BIOS, PSG e som são simulados.

Uso: python3 simular_rom.py [cenário ...]   (sem argumentos, roda todos em paralelo)
Precisa do pacote Python "z80".
"""
import ctypes
import subprocess
import sys
import tempfile
from pathlib import Path

import z80

RAIZ = Path(__file__).resolve().parents[2]
TESTES = Path(__file__).resolve().parent
QUADRO = 59736      # ciclos do Z80 por quadro, a 60 Hz
PASSO = 300         # ciclos entre avanços do relógio da rede
C = """
void zerar(void) { sim_zerar(); r.audio_max_us = 3000; r.audio_orcamento_us = 11609; }
void esc(int d, int v) { rede_escrever(&r, d, (uint8_t)v); }
int le(int d) { return rede_ler(&r, d); }
void passar(unsigned us) { sim_passar(us); }
void pausar(unsigned us) { sim_agora += us; }   // os dois núcleos parados
void rede_ruim(int l, int p, int pc, int w) { sim.latencia_us = l; sim.perder_1_em = p; sim.pc_vivo = pc; sim.estado_wifi = w; }
void diag(int i, int v) { r.flash_diag[i] = (uint8_t)v; }
void irc(void) { memset(&s, 0, sizeof s); sim_tcp = tcp; }
void irc_derrubar(int seg) { derrubar(seg); }
void irc_recusar(int erro, int motivo) { s.abrir_erro = erro; s.abrir_motivo = motivo; }
int irc_opcoes(void) { return s.opcoes; }
int ultimo(char *d) { memcpy(d, sim.ultimo_envio, sim.ultimo_envio_n); return sim.ultimo_envio_n; }
"""


def carregar(tmp):
    c, so = Path(tmp) / "r.c", str(Path(tmp) / "r.so")
    c.write_text(f'#include "{TESTES}/servidor_irc.h"\n{C}')
    subprocess.run(["gcc", "-shared", "-fPIC", "-O2", str(c), "-o", so], check=True)
    return ctypes.CDLL(so)


class Flash:
    """Flash do Yamanooto vista pela ROM: só aceita as sequências exatas."""

    def __init__(self, s, pausa_us):
        self.s, self.pausa, self.wren, self.banco = s, pausa_us, False, 2
        self.setores = {b: bytearray(b"\xFF" * 0x2000) for b in (4, 5)}
        self.seq, self.registros, self.ruins, self.cancelados = [], 0, 0, 0
        s.m.set_write_callback(self.escreve)
        s.m.mark_addrs(0x4000, 0x8000, s.m.WRITE_MARK)

    @property
    def dados(self):
        return self.setores.get(self.banco, self.setores[4])

    @dados.setter
    def dados(self, d):
        self.setores[4] = d

    def escreve(self, a, v):
        if a == 0x7FFF:
            self.wren = v == 0x10
            self.ruins += bool(self.seq)
            return
        if not self.wren:
            if a == 0x9000:
                self.banco = v
                if v in self.setores: self.s.m.set_memory_block(0x8000, bytes(self.dados))
            return
        q = self.seq
        if v == 0xF0 and not q:
            self.cancelados += 1
            return
        q.append((a, v))
        n = len(q)
        if q[:2] != [(0x4AAA, 0xAA), (0x4555, 0x55)][:n]: self.ruins += 1; q.clear(); return
        if n < 3: return
        assert self.banco in self.setores
        if q[2] == (0x4AAA, 0x80):
            if n < 6: return
            assert q[3:5] == q[:2] and v == 0x30 and 0x8000 <= a < 0xA000, q
            self.dados[:] = b"\xFF" * 0x2000
        else:
            p = q[2][0]
            assert q[2][1] == 0x25 and p % 32 == 0 and 0x8000 <= p < 0xA000, q
            if n == 4: assert q[3] == (p, 31), q
            if n < 37: return
            assert [x for x, _ in q[4:36]] == list(range(p, p + 32)) and v == 0x29 and a >> 13 == 4, q
            if getattr(self, "perder_f0", False) and 0xF0 in [d for _, d in q[4:36]]: q.clear(); return
            for x, d in q[4:36]: self.dados[x - 0x8000] &= d
        q.clear()
        self.registros += 1
        self.s.lib.pausar(self.pausa)
        self.s.m.set_memory_block(0x8000, bytes(self.dados))


class MSX:
    def __init__(self, lib, nome, versao, defeito=None):
        self.lib, self.defeito = lib, defeito
        rom = (RAIZ / f"rom_teste/out/{nome}.rom").read_bytes()
        m = self.m = z80.Z80Machine()
        lib.zerar()
        bios = bytearray(b"\xC9" * 0x4000)
        bios[0x2D] = versao
        m.set_memory_block(0, bytes(bios))
        m.set_memory_block(0x4000, rom[:0x4000])
        m.set_memory_block(0x8000, bytes(0x8000))
        self.tela, self.pos, self.psg, self.cpus = {}, [1, 1], {"r": 0}, []
        self.n, self.linhas, self.diag, self.ultima, self.enaslt = 0, [], [], None, None
        self.quadros = self.ciclos = self.descartes = 0
        m.set_input_callback(self.entra)
        m.set_output_callback(self.sai)
        self.alvos = (0x24, 0xA2, 0xC6, 0x6C, 0x9C, 0x9F, 0x138, 0x180)
        for a in self.alvos:
            m.set_breakpoint(a)
        m.pc, m.sp = rom[2] | rom[3] << 8, 0xF000

    def entra(self, porta):
        p = porta & 0xFF
        self.lib.passar(3)
        if p in (0x5C, 0x5D) and self.defeito != "sem firmware":
            self.n += 1
            v = self.lib.le(p & 1)
            return v ^ 4 if self.defeito == "bit" and p == 0x5D and self.n % 5000 == 0 else v
        if p == 0xA2:
            return self.psg.get(self.psg["r"], 0) ^ (self.defeito == "psg")
        return 0xF4 if p == 0xA8 else 0xFF

    def sai(self, porta, v):
        p = porta & 0xFF
        self.lib.passar(3)
        if p in (0x5C, 0x5D):
            self.n += 1
            if self.defeito == "perda" and self.n % 7000 == 0:
                self.descartes += 1
            else:
                self.lib.esc(p & 1, v)
        elif p == 0xA0:
            self.psg["r"] = v
        elif p == 0xA1:
            self.psg[self.psg["r"]] = v

    def rodar(self, quadros, parar=lambda s: False):
        m, fim = self.m, self.quadros + quadros
        b = ctypes.create_string_buffer(400)
        while self.quadros < fim and not parar(self):
            m.ticks_to_stop = PASSO
            m.run()
            pc = m.pc
            if pc in self.alvos:
                if pc == 0xA2:
                    self.tela[(self.pos[1], self.pos[0])] = chr(m.a)
                    self.pos[0] += 1
                elif pc == 0xC6: self.pos[:] = [m.h, m.l]
                elif pc == 0x138: m.a = 0xF4
                elif pc == 0x24: self.enaslt = (m.a, m.h)
                elif pc == 0x180: self.cpus.append(m.a)
                elif pc == 0x9C: m.f |= 0x40            # sem tecla
                sp = m.sp                               # RET
                m.pc = m.memory[sp] | m.memory[sp + 1] << 8
                m.sp = sp + 2
                continue
            self.lib.passar(round(PASSO / 3.58))
            n = self.lib.ultimo(b)
            if n and b.raw[:1] == b"R" and self.ultima != b.raw[1:3]:
                l = (b.raw[1:3], b.raw[3:n].decode("ascii", "replace"))
                self.ultima = l[0]
                (self.diag if l[1][:4] in ("ant ", "dep ") else self.linhas).append(l)
            self.ciclos += PASSO
            if self.ciclos >= QUADRO:
                self.ciclos -= QUADRO
                self.quadros += 1
                j = (m.memory[0xFC9E] | m.memory[0xFC9F] << 8) + 1
                m.memory[0xFC9E], m.memory[0xFC9F] = j & 0xFF, j >> 8 & 0xFF

    def texto(self):
        return "\n".join("".join(self.tela.get((l, c), " ") for c in range(1, 41)).rstrip()
                         for l in range(1, 24)).rstrip()


def tem(texto):
    return lambda s: s.quadros % 20 == 0 and texto in s.texto()


def portas(lib):
    s = MSX(lib, "teste_portas", 3)
    s.rodar(4000, tem("Rodadas:     00002"))
    s.rodar(10)
    t = s.texto()
    assert "Sem erros" in t and "BUSDIR: OK" in t and s.cpus[:2] == [0x80, 0x81] and s.enaslt == (1, 0x80), t
    print("portas: sem erros, em Z80 e R800")


def portas_defeitos(lib):
    for d in ("bit", "perda", "psg"):
        s = MSX(lib, "teste_portas", 0, d)
        s.rodar(4000, tem("Rodadas:     00001"))
        s.rodar(10)                     # a ROM escreve o contador antes do resultado
        assert d != "perda" or s.descartes, "nenhuma escrita foi descartada"
        assert "HA ERROS" in s.texto() and not s.cpus, (d, s.texto())
    print("portas: defeitos plantados acusados")


def rede(lib):
    s = MSX(lib, "teste_rede", 3)
    s.rodar(8000, lambda s: len(s.linhas) >= 6 and tem("Rodadas:  00006")(s))
    t = s.texto()
    print(t)
    print("\n".join(l for _, l in s.linhas))
    assert len(s.linhas) == 6 and "PC: 192.0.2.16" in t, t
    for i, (_, l) in enumerate(s.linhas):
        p = l.split()
        assert l.startswith(("Z80", "R800")[i // 3] + " ") and p[1] == ("-", "SCC", "FM")[i % 3], l
        assert "voltaram 600 " in l and "erros 0 rom 0 mod 0,0,0" in l, l
        med = int(l.split(" ms ")[1].split()[0])
        assert 4 <= med <= 8, l
    print("rede: tudo voltou, medida coerente com os 4 ms simulados")


def gravar(lib):
    s = MSX(lib, "teste_gravar", 3)
    f = Flash(s, 1500)
    s.rodar(16000, tem("TERMINADO"))
    print(s.texto())
    print("\n".join(l for _, l in s.linhas))
    assert s.linhas[-1][1] == "FIM" and len(s.linhas) == 17 and not f.ruins and not f.cancelados, (len(s.linhas), f.ruins)
    for i, (_, l) in enumerate(s.linhas[:-1]):
        assert "voltaram 600 " in l and "erros 0 rom 0 mod 0,0,0" in l, l
        g, e, us = l.split(" grav ")[1][:-2].split(",")
        assert int(g) == 10 * (i + 1) and e == "0" and 1500 <= int(us) < 3000, l
    assert f.registros == 160 * 9 and len(s.diag) == 17 and all(len(l) == 36 for _, l in s.diag), s.diag
    print(f"gravação: 160 saves certos, {f.registros} registros do diário")


def gravar_defeito(lib):
    s = MSX(lib, "teste_gravar", 0)
    f = Flash(s, 1500)
    s.rodar(700, lambda s: f.registros >= 20)
    f.dados = Defeituosa(f.dados)
    s.rodar(2000, lambda s: len(s.linhas) >= 2)
    assert int(s.linhas[-1][1].split(" grav ")[1].split(",")[1]) > 0, s.linhas
    print("gravação: byte estragado na flash é acusado")

    # Bloco que nunca é gravado (o defeito do 0xF0 na v1.20): acusa, sem travar.
    s = MSX(lib, "teste_gravar", 0)
    f = Flash(s, 1500)
    f.perder_f0 = True
    s.rodar(9000, lambda s: s.linhas)
    assert s.linhas and int(s.linhas[0][1].split(" grav ")[1].split(",")[1]) > 0 and f.cancelados, s.linhas
    print("gravação: bloco perdido é acusado, sem travar")


class Defeituosa(bytearray):
    def __setitem__(self, i, v):
        super().__setitem__(i, v & 0xFE if i == 77 else v)


def religar(lib):
    def ligar(setores=None, diag=()):
        s = MSX(lib, "teste_religar", 0)
        f = Flash(s, 1500)
        if setores: f.setores = setores
        for i, v in ((0, 1), *diag): lib.diag(i, v)
        s.rodar(400)
        assert not f.ruins and not f.cancelados
        return s.texto(), f

    t, f = ligar(diag=((12, 0x10), (13, 0x27)))     # apagou o diário ao ligar
    assert "PRIMEIRA VEZ" in t and "PODE DESLIGAR" in t and "10000" in t and f.registros == 18, t
    for n in (1, 2, 3):
        t, f = ligar(f.setores)
        assert "RECUPERADO" in t and f"{n:05}" in t and f"{n + 1:05}" in t and f.registros == 9, t
    print(t)
    guardado = f.setores
    t, f = ligar(guardado, ((8, 9),))                       # só reset
    assert "NAO FOI DESLIGADO" in t and "RECUPERADO" not in t and not f.registros, t
    for banco, i, v in ((4, 100, 0), (5, 255, 1), (4, 0x900, 0)):
        x = {b: bytearray(d) for b, d in guardado.items()}
        x[banco][i] = v
        t, f = ligar(x)
        assert "NAO VOLTOU" in t and not f.registros, t
    t, f = ligar({4: bytearray(b"\xFF" * 0x2000), 5: guardado[5]})
    assert "Save A: SUMIU" in t and not f.registros, t
    t, f = ligar(diag=((0, 0),))
    assert "PSRAM: FALHOU" in t and not f.registros, t
    print("religar: save conferido a cada partida; reset, estrago e sumiço acusados")


def rede_perdas(lib):
    s = MSX(lib, "teste_rede", 0)
    lib.rede_ruim(40000, 20, 1, 5)
    s.rodar(4000, lambda s: len(s.linhas) >= 2)
    l = s.linhas[0][1]
    v, p = int(l.split("voltaram ")[1].split()[0]), l.split(" ms ")[1].split()
    assert 540 < v < 595 and 38 <= int(p[0]) <= 45 and p[2] == "--" and "erros 0" in l, l
    print("rede: 5% de perda e 40 ms:", l)


def rede_quedas(lib):
    s = MSX(lib, "teste_rede", 0)
    lib.rede_ruim(4000, 0, 0, 1)
    s.rodar(200)
    assert "esperando a rede" in s.texto(), s.texto()
    lib.rede_ruim(4000, 0, 0, 5)
    s.rodar(400)
    assert "PC: procurando" in s.texto(), s.texto()
    lib.rede_ruim(4000, 0, 1, 5)
    s.rodar(2500, lambda s: s.linhas)
    lib.rede_ruim(4000, 0, 0, 5)        # o PC some
    s.rodar(2500, tem("PC: procurando"))
    assert "PC: procurando" in s.texto(), s.texto()
    n = len(s.linhas)
    lib.rede_ruim(4000, 0, 1, 5)
    s.rodar(2500, lambda s: len(s.linhas) > n)
    assert "voltaram 600" in s.linhas[-1][1], s.linhas
    print("rede: WiFi atrasado e PC que some e volta, recuperados")


def irc(lib):
    s = MSX(lib, "teste_irc", 3)
    lib.irc()
    s.rodar(9000, tem("Voltas:   00001"))
    s.rodar(30)
    t = s.texto()
    print(t)
    assert t.count("10 de 10") == 3 and "Quedas:   00000" in t and "TUDO CERTO" in t and lib.irc_opcoes() == 12, t
    lib.irc_derrubar(20)
    s.rodar(200)
    assert "vai tentar de novo" in s.texto() and "caiu" in s.texto(), s.texto()
    s.rodar(9000, tem("Voltas:   00003"))
    assert "Quedas:   00001" in s.texto(), s.texto()

    s = MSX(lib, "teste_irc", 0)
    lib.irc()
    lib.irc_recusar(4, 11)
    s.rodar(600)
    assert "desistiu" in s.texto() and "certificado" in s.texto() and "00011" in s.texto(), s.texto()
    print("irc: entra, conversa, volta da queda e acusa certificado errado")


def sem_firmware(lib):
    for nome in ("teste_portas", "teste_rede", "teste_gravar", "teste_religar", "teste_blocos", "teste_irc"):
        s = MSX(lib, nome, 0, "sem firmware")
        s.rodar(60)
        assert "NAO ENCONTRAD" in s.texto()
    print("sem o firmware: avisam e param")


CENARIOS = (portas, portas_defeitos, rede, gravar, gravar_defeito, religar, rede_perdas, rede_quedas, irc, sem_firmware)


def main():
    if len(sys.argv) < 2:
        ps = [subprocess.Popen([sys.executable, __file__, c.__name__]) for c in CENARIOS]
        falhas = [c.__name__ for c, p in zip(CENARIOS, ps) if p.wait()]
        print("ROMs:", f"FALHOU {falhas}" if falhas else "tudo certo")
        return bool(falhas)
    with tempfile.TemporaryDirectory() as tmp:
        lib = carregar(tmp)
        for c in CENARIOS:
            if c.__name__ in sys.argv[1:]:
                c(lib)
    return 0


if __name__ == "__main__":
    sys.exit(main())
