#!/usr/bin/env python3
"""Servidor MCP de verdade, falando por uma serial (pty) com o Z80 emulado e o dbg.h, e com o openMSX.
O jogo de teste usa o mapper Konami SCC, que o Yamanooto também aceita."""
import json
import os
import pty
import subprocess
import sys
import tempfile
import termios
import threading
import time
import tty
from pathlib import Path

from msx_sim import MSX, montar_jogo

RAIZ = Path(__file__).resolve().parents[1]


class PlacaFalsa(threading.Thread):
    def __init__(self, msx):
        super().__init__(daemon=True)
        import ctypes
        self.x, self.b, self.fim = msx, ctypes.create_string_buffer(8192), False
        self.m, self.s = pty.openpty()
        tty.setraw(self.s, termios.TCSANOW)
        os.set_blocking(self.m, False)
        self.porta = os.ttyname(self.s)

    def run(self):
        while not self.fim:
            try:
                d = os.read(self.m, 4096)
            except BlockingIOError:
                d = b""
            if d:
                self.x.lib.envia(d)
            self.x.andar(200, 0.01)
            n = self.x.lib.recebe(self.b)
            if n:
                os.write(self.m, self.b.raw[:n])


class Cliente:
    def __init__(self, porta):
        self.n = 0
        self.p = subprocess.Popen([sys.executable, str(RAIZ / "tool/servidor_mcp.py")], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, env=dict(os.environ, PVDBG_PORTA=porta))

    def pedir(self, metodo, **k):
        self.n += 1
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.n, "method": metodo, "params": k}) + "\n")
        self.p.stdin.flush()
        r = json.loads(self.p.stdout.readline())
        assert r["id"] == self.n and r["jsonrpc"] == "2.0"
        return r["result"]

    def __call__(self, ferramenta, erro=False, **a):
        r = self.pedir("tools/call", name=ferramenta, arguments=a)
        t = r["content"][0]["text"]
        assert bool(r.get("isError")) == erro, (ferramenta, a, t)
        return t


def main():
    rom, sim = montar_jogo()
    with tempfile.TemporaryDirectory() as t:
        arq = Path(t) / "jogo.rom"
        arq.write_bytes(rom)
        (Path(t) / "jogo.map").write_text("\n".join(f"     {v:08X}  {n}" for n, v in sim.items()))
        x = MSX(rom, sim, t)
        placa = PlacaFalsa(x)
        c = Cliente(placa.porta)
        try:
            assert c.pedir("initialize", protocolVersion="2025-06-18")["serverInfo"]["name"] == "depurador-msx"
            assert len(c.pedir("tools/list")["tools"]) == 14
            c("simbolos", map=str(Path(t) / "jogo.map"))
            assert "Sem conversa" in c("estado", erro=True)      # MSX desligado
            placa.start()
            assert "próximo reset" in c("parar_no_reset", endereco="p1")
            c("breakpoint", endereco="p1")                       # reconecta sozinho
            print(c("continuar", segundos=10))
            assert f"parado em {sim['p1']:04X}h <p1>" in c("estado")
            assert "rodando" not in c("passo", vezes=5)
            c("breakpoint", endereco="p1", remover=True)
            assert "não encontrada" in c("abrir_openmsx", erro=True, rom="/nao/existe.rom")
            assert "Abra o emulador" in c("comparar", erro=True)

            r = c("abrir_openmsx", rom=str(arq), oculto=True)
            assert f"openmsx: parado em {sim['init']:04X}h <init>" in r, r
            # Os dois na mesma volta do jogo
            for alvo in ("placa", "openmsx"):
                c("breakpoint", endereco="fim", alvo=alvo)
                r = c("continuar", segundos=10, alvo=alvo)
                assert "<fim>" in r, r
            r = c("comparar", endereco="C000h", tamanho=4)
            print(r)
            assert "0 bytes diferentes" in r and "\n" not in r, r
            c("escrever_memoria", endereco="C003h", dados="99")
            r = c("comparar", endereco="C000h", tamanho=4)
            assert "1 bytes diferentes" in r and "C003h" in r, r
            assert c("ler_memoria", endereco="4000h", tamanho=2, alvo="openmsx")[6:11] == "41 42"
            assert c("registrador", nome="DE", valor="CAFEh").count("DE=CAFE") == 1
            c("registrador", erro=True, nome="XX", valor="1")
            c("ler_memoria", erro=True, endereco="nada")
            assert "HALT" in c("desmontar", endereco="fim", linhas=2)
            c("abrir_openmsx", rom=str(arq), oculto=True)
            c("breakpoint", endereco="banco", banco=5, alvo="openmsx")
            assert "bancos [0, 1, 5, 3]" in c("continuar", alvo="openmsx", segundos=20)
            assert "parado" in c("passo", vezes=3, alvo="openmsx")
        finally:
            placa.fim = True
            c.p.stdin.close()
            c.p.wait(10)
    print("MCP: tudo certo, com a placa simulada e o openMSX")


if __name__ == "__main__":
    main()
