#!/usr/bin/env python3
"""Roda irc_real.c no PC: módulo WiFi simulado, servidores de verdade."""
import os
import select
import socket
import ssl
import subprocess
import tempfile
from pathlib import Path

AQUI = Path(__file__).resolve().parent


def simular(exe: str) -> str:
    p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
    con, buf, vivo = None, b"", False

    def ler(n: int) -> bytes:
        r = b""
        while len(r) < n:
            if not (d := os.read(p.stdout.fileno(), n - len(r))):
                raise EOFError
            r += d
        return r

    def responder(f: int, erro: int, d: bytes = b"") -> None:
        p.stdin.write(bytes([f, erro]) + len(d).to_bytes(2, "big") + d)

    def puxar() -> None:
        nonlocal buf, vivo
        while vivo and len(buf) < 4096:
            if not (getattr(con, "pending", int)() or select.select([con], [], [], 0)[0]):
                return
            try:
                d = con.recv(2048)
            except (TimeoutError, ssl.SSLWantReadError):
                return                  # registro de SSL ainda incompleto
            except OSError:
                d = b""
            vivo = bool(d)
            buf += d

    try:
        while True:
            f = ler(1)[0]
            if f == ord("V"):
                p.stdin.write(b"V\x01\x04")
                continue
            if f == ord("g"):
                responder(f, 0, b"\x05rede\0")
                continue
            d = ler(int.from_bytes(ler(2), "big"))
            if f == 6:
                responder(f, 0, socket.inet_aton(socket.gethostbyname(d.decode())))
            elif f == 13:
                usa = d[10] & 4
                con = socket.create_connection((socket.inet_ntoa(d[:4]), int.from_bytes(d[4:6], "little")), 15)
                if usa:
                    c = ssl.create_default_context()
                    c.maximum_version = ssl.TLSVersion.TLSv1_2      # o do módulo
                    if not d[10] & 8:
                        c.check_hostname, c.verify_mode = False, ssl.CERT_NONE
                    try:
                        con = c.wrap_socket(con, server_hostname=d[11:].rstrip(b"\0").decode())
                    except ssl.SSLError as e:
                        con.close()
                        con = None
                        responder(f, 11, b"\x0b" if "ostname" in str(e) else b"\x13")
                        continue
                con.settimeout(0.05)
                buf, vivo = b"", True
                responder(f, 0, b"\x01")
            elif f == 9:
                responder(f, 0)
            elif f == 14:
                if con:
                    con.close()
                con, vivo = None, False
                responder(f, 0)
            elif not con:
                responder(f, 11)
            elif f == 16:
                puxar()
                responder(f, 0, bytes([1, 4 if vivo or buf else 7]) + bytes(14))
            elif f == 17:
                try:
                    con.sendall(d[2:])
                    erro = 0
                except OSError:
                    vivo, erro = False, 12
                responder(f, erro)
            elif f == 18:
                puxar()
                n = int.from_bytes(d[1:3], "little")
                responder(f, 0, b"\0\0" + buf[:n] if buf else b"")
                buf = buf[n:]
    except (EOFError, BrokenPipeError):
        pass
    saida = p.stderr.read().decode()
    if p.wait():
        saida += f"SAIU COM {p.returncode}\n"
    return saida


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as t:
        exe = t + "/irc_real"
        subprocess.run(["gcc", "-DNO_PC", "-Wall", "-Wextra", "-g", "-fsanitize=address,undefined",
                        str(AQUI / "irc_real.c"), "-o", exe], check=True)
        print(simular(exe))
