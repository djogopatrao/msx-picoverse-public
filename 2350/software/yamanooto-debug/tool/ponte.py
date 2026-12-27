#!/usr/bin/env python3
"""Roda no computador ligado à placa e a oferece na rede local, para o servidor MCP de outra máquina.
Uso: python3 ponte.py [--porta 2350] [--serial /dev/ttyACM0]"""
import argparse
import hmac
import secrets
import socket
import threading

from alvo import Erro
from placa import abrir_canal, prova


def atender(s, senha, serial):
    s.settimeout(5)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    d = secrets.token_hex(16).encode()
    s.sendall(d + b"\n")
    r = b""
    while not r.endswith(b"\n") and len(r) < 100:
        b = s.recv(100)
        if not b:
            return "saiu"
        r += b
    if not hmac.compare_digest(r.strip(), prova(senha, d)):
        s.sendall("a senha está errada\n".encode())
        return "senha errada"
    try:
        c = abrir_canal(serial)         # só depois da senha
    except (Erro, OSError) as e:
        s.sendall(f"{e}\n".encode())
        raise
    fim = threading.Event()

    def volta():
        try:
            while not fim.is_set():
                b = c._ler(0.2)
                if b:
                    s.sendall(b)
        except OSError:
            pass
        fim.set()

    try:
        s.sendall(b"ok\n")
        t = threading.Thread(target=volta, daemon=True)
        t.start()
        s.settimeout(0.5)
        while not fim.is_set():
            try:
                b = s.recv(4096)
            except TimeoutError:
                continue
            if not b:
                break
            c._escrever(b)
    finally:
        fim.set()
        t.join(3)
        c.fechar()
    return "encerrada"


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--porta", type=int, default=2350)
    p.add_argument("--serial")
    p.add_argument("--senha", default=secrets.token_hex(4), help="padrão: sorteada")
    a = p.parse_args()
    with socket.create_server(("", a.porta)) as srv:
        try:                            # só para descobrir o endereço local; nada é enviado
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as u:
                u.connect(("192.0.2.1", 9))
                ip = u.getsockname()[0]
        except OSError:
            ip = "ENDEREÇO-DESTE-COMPUTADOR"
        print(f"No outro computador:\n  PVDBG_PORTA=tcp:{ip}:{srv.getsockname()[1]} PVDBG_SENHA={a.senha}\nCtrl+C encerra.", flush=True)
        while True:
            s, de = srv.accept()
            with s:
                try:
                    r = atender(s, a.senha, a.serial)
                except (Erro, OSError) as e:
                    r = str(e)
            print(f"{de[0]}: {r}", flush=True)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
