#!/usr/bin/env python3
"""Lado do PC do teste de eco: devolve os pacotes e guarda os resultados.

Uso: python3 eco_pc.py [arquivo de resultados]
Termina sozinho quando o cartucho avisa que acabou.
"""
import socket
import sys
import time

PORTA = 23644


def main() -> None:
    saida = open(sys.argv[1], "w", encoding="utf-8") if len(sys.argv) > 1 else None
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("0.0.0.0", PORTA))
    print(f"Esperando o cartucho na porta UDP {PORTA}...", flush=True)
    vistas = set()
    fim = None
    while fim is None or time.monotonic() < fim:
        # Depois do FIM, ainda confirma linhas repetidas por 2 s.
        s.settimeout(None if fim is None else max(0.01, fim - time.monotonic()))
        try:
            dados, origem = s.recvfrom(2048)
        except TimeoutError:
            break
        if not dados:
            continue
        if dados[:1] == b"E":
            s.sendto(dados, origem)
        elif dados == b"Q":
            s.sendto(b"A", origem)
            if not vistas:
                print(f"Cartucho encontrado: {origem[0]}", flush=True)
        elif dados[:1] == b"R" and len(dados) >= 3:
            s.sendto(dados[:3], origem)
            # Compara a linha inteira: o número recomeça quando o MSX é religado.
            if dados in vistas:
                continue
            vistas.add(dados)
            linha = dados[3:].decode("utf-8", "replace")
            print(linha, flush=True)
            if saida:
                saida.write(linha + "\n")
                saida.flush()
            if linha == "FIM":
                fim = time.monotonic() + 2


if __name__ == "__main__":
    main()
