"""Símbolos do SDCC: os globais vêm do .map; os static, do .sym de mesmo nome ao lado dele."""
import re
from pathlib import Path


def ler(mapa):
    mapa = Path(mapa)
    t = mapa.read_text(errors="replace")
    glob = {n: int(v, 16) & 0xFFFF for v, n in re.findall(r"\b([0-9A-F]{8})  ([A-Za-z_]\w*)", t) if not re.match(r"[sl]__", n)}
    sym = mapa.with_suffix(".sym")
    if not sym.is_file():
        return glob, []
    areas = {n: (int(a, 16), int(s, 16)) for n, a, s in re.findall(r"^(_\w+) +([0-9A-F]{8}) +([0-9A-F]{8}) =.*bytes", t, re.M)}
    s = sym.read_text(errors="replace")
    mod = {int(i): (n, int(k, 16)) for i, n, k in re.findall(r"^ +(\d+) (_\w+) +size +([0-9A-F]+) +flags", s, re.M)}
    linhas = [(int(i), n, int(v, 16), g) for i, n, v, g in re.findall(r"^ +(\d+) +([A-Za-z_]\w*) +([0-9A-F]{8}) (G?)R", s, re.M)]
    base, supostas = {}, []
    for i, (nome, tam) in mod.items():
        if not tam or nome not in areas:
            continue
        b = {glob[n] - v for k, n, v, g in linhas if k == i and g and n in glob}
        if len(b) == 1:
            base[i] = b.pop()
        elif not b:                         # sem global para conferir: supõe que o módulo é o último da área
            base[i] = areas[nome][0] + areas[nome][1] - tam
            if areas[nome][1] != tam:
                supostas.append(nome)
    r = {n: base[i] + v & 0xFFFF for i, n, v, g in linhas if i in base and not n.startswith(("___str", "__xinit"))}
    return {**r, **glob}, supostas
