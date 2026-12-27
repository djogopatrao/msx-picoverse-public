"""Foto da tela em SCREEN 5 (página 0), em PNG, lida da VRAM do alvo parado."""
import struct
import zlib

LINHAS = 212


def png(vram, paleta):
    """paleta: 16 trios de 0 a 7 (vermelho, verde, azul)."""
    cor = [bytes(c * 255 // 7 for c in p) for p in paleta]
    linhas = b"".join(b"\0" + b"".join(cor[b >> 4] + cor[b & 15] for b in vram[y * 128:y * 128 + 128]) for y in range(len(vram) // 128))

    def bloco(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return (b"\x89PNG\r\n\x1a\n" + bloco(b"IHDR", struct.pack(">2I5B", 256, len(vram) // 128, 8, 2, 0, 0, 0))
            + bloco(b"IDAT", zlib.compress(linhas)) + bloco(b"IEND", b""))
