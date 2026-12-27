#!/usr/bin/env python3
"""Servidor MCP (stdio, sem dependências) para depurar um jogo no MSX real, no openMSX, ou nos dois."""
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from alvo import Erro                       # noqa: E402
from openmsx import OpenMSX                 # noqa: E402
from placa import Placa                     # noqa: E402
from simbolos import ler as ler_simbolos    # noqa: E402

VERSOES = ("2025-06-18", "2025-03-26", "2024-11-05")
AJUDA = """Depura uma ROM no MSX real (alvo "placa", cartucho PicoVerse 2350 ligado por USB) e no openMSX (alvo "openmsx").
Só dá para ler memória e registradores com o programa parado num breakpoint. Na placa, breakpoints só funcionam em
código do cartucho (4000h a BFFDh); para parar no início da ROM, use parar_no_reset e peça à pessoa
para apertar o reset do MSX. Um reset comum apaga os breakpoints da placa. Não ponha breakpoint em cima de dados: na placa, o jogo leria um byte errado.
Parado, o MSX não atende interrupções nem atualiza o som. O jogo não tem como ser pausado sem breakpoint.
Endereços: "C000h", "0xC000" ou um símbolo do .map carregado com simbolos."""

alvos, nomes = {"placa": Placa()}, {}


def alvo(a):
    n = a.get("alvo", "placa")
    if n not in ("placa", "openmsx"):
        raise Erro('alvo: "placa" ou "openmsx"')
    if n not in alvos:
        raise Erro("Abra o emulador antes, com abrir_openmsx")
    return alvos[n]


def num(v, maximo=0xFFFF):
    if isinstance(v, str):
        t = v.strip()
        if t in nomes:
            v = nomes[t]
        elif re.fullmatch(r"0[xX][0-9a-fA-F]+", t):
            v = int(t, 16)
        elif re.fullmatch(r"[0-9a-fA-F]+[hH]", t):
            v = int(t[:-1], 16)
        elif re.fullmatch(r"[0-9]+", t):
            v = int(t)
        else:
            raise Erro(f"Número ou símbolo desconhecido: {v}")
    if not isinstance(v, int) or isinstance(v, bool) or not 0 <= v <= maximo:
        raise Erro(f"Valor fora da faixa: {v}")
    return v


def simbolo(a):
    p = [(v, n) for n, v in nomes.items() if v <= a < v + 0x400]
    if not p:
        return ""
    v, n = max(p)
    return f" <{n}+{a - v}>" if a > v else f" <{n}>"


def situacao(t, e):
    if not e["parado"]:
        s = f"{t.nome}: rodando ({e['paradas']} paradas até agora)"
    else:
        pc = e["pc"]
        s = f"{t.nome}: parado em {pc:04X}h{simbolo(pc)}, bancos {t.bancos()}\n{t.registradores().texto()}\n{t.listagem(pc, 5)}"
    if e.get("leituras_de_dado_em_breakpoint"):
        s += (f"\nAVISO: {e['leituras_de_dado_em_breakpoint']} vezes o jogo leu como dado um endereço com breakpoint, "
              "e recebeu um byte errado. Confira se o breakpoint está no começo de uma instrução.")
    return s


def abrir_openmsx(a):
    if "openmsx" in alvos:
        alvos.pop("openmsx").fechar()
    rom = Path(a["rom"]).expanduser()
    if not rom.is_file():
        raise Erro(f"ROM não encontrada: {rom}")
    ext = a.get("extensoes") or []
    if not isinstance(ext, list) or not all(isinstance(e, str) and re.fullmatch(r"\w[\w.+-]*", e) for e in ext):
        raise Erro('extensoes: lista de nomes, como ["gfx9000"]')
    t = OpenMSX(rom, a.get("tipo", "Yamanooto"), a.get("maquina", "C-BIOS_MSX2+"), oculto=bool(a.get("oculto")), extensoes=ext)
    alvos["openmsx"] = t
    init = int.from_bytes(rom.read_bytes()[2:4], "little")
    if a.get("parar_no_init", True):
        t.por(init)
    t.ligar()
    if not a.get("parar_no_init", True):
        return "openMSX aberto e rodando"
    e = t.esperar(20)
    t.tirar(init)
    return situacao(t, e)


def simbolos(a):
    f = Path(a["map"]).expanduser()
    if not f.is_file():
        raise Erro(f"Arquivo não encontrado: {f}")
    novos, supostas = ler_simbolos(f)
    nomes.clear()
    nomes.update(novos)
    return f"{len(novos)} símbolos" + (f"; os static de {', '.join(supostas)} são supostos" if supostas else "")


def breakpoint_(a):
    t, e = alvo(a), num(a["endereco"])
    b = None if a.get("banco") is None else num(a["banco"], 0x3FF)
    if a.get("remover"):
        t.tirar(e, b)
    else:
        t.por(e, b)
    return breakpoints(a)


def breakpoints(a):
    return "\n".join(f"{e:04X}h{simbolo(e)}" + ("" if b is None else f" no banco {b}")
                     for e, b in sorted(alvo(a).breakpoints(), key=lambda x: (x[0], x[1] or 0))) or "nenhum breakpoint"


def parar_no_reset(a):
    t = alvos["placa"]
    e = num(a["endereco"])
    t.por(e)
    t.armar()
    return (f"Pronto: no próximo reset, e só nele, o MSX para em {e:04X}h{simbolo(e)}, junto com os outros breakpoints. "
            "Peça à pessoa para apertar o reset e use continuar para esperar.")


def continuar(a):
    t = alvo(a)
    s = min(max(float(a.get("segundos", 5)), 0), 60)
    e = t.estado()
    return situacao(t, t.continuar(s) if e["parado"] else t.esperar(s))


def passo(a):
    t = alvo(a)
    n = max(1, num(a.get("vezes", 1), 500))
    e, feitos = None, 0
    try:
        for feitos in range(1, n + 1):
            e = t.passo(bool(a.get("por_cima")))
            if not e["parado"]:
                break
    except Erro as x:
        if feitos < 2:
            raise
        return f"{x}\n" + situacao(t, t.estado())
    return situacao(t, e)


def registrador(a):
    t = alvo(a)
    r = t.registradores()
    n = a["nome"].upper()
    if n not in r:
        raise Erro("Registradores: " + " ".join(r))
    r[n] = num(a["valor"], 1 if n == "IFF" else 0xFF if n == "I" else 0xFFFF)
    t.mudar_registradores(r)
    return t.registradores().texto()


def ler_memoria(a):
    e, n = num(a["endereco"]), num(a.get("tamanho", 64), 4096)
    if not n or e + n > 0x10000:
        raise Erro("Faixa inválida")
    d = alvo(a).ler(e, n)
    return "\n".join(f"{e + i:04X}  {d[i:i + 16].hex(' '):<47}  " +
                     "".join(chr(c) if 32 <= c < 127 else "." for c in d[i:i + 16]) for i in range(0, n, 16))


def hexa(a):
    try:
        d = bytes.fromhex(a["dados"])
    except ValueError:
        raise Erro("dados: bytes em hexadecimal, como 'CD 00 C0'") from None
    if not 0 < len(d) <= 4096:
        raise Erro("De 1 a 4096 bytes")
    return d


def escrever_memoria(a):
    e, d = num(a["endereco"]), hexa(a)
    if e + len(d) > 0x10000:
        raise Erro("Faixa inválida")
    alvo(a).escrever(e, d)
    return f"{len(d)} bytes escritos em {e:04X}h"


def porta(a):
    p = num(a["porta"], 0xFF)
    if "dados" in a:
        d = hexa(a)
        for i in range(0, len(d), 256):
            alvo(a).saida(p, d[i:i + 256])
        return f"{len(d)} bytes na porta {p:02X}h"
    return alvo(a).entrada(p, max(1, num(a.get("tamanho", 1), 256))).hex(" ")


def comparar(a):
    if "openmsx" not in alvos:
        raise Erro("Abra o emulador antes, com abrir_openmsx")
    x, y = alvos["placa"], alvos["openmsx"]
    rx, ry = x.registradores(), y.registradores()
    s = [f"{n}: placa {rx[n]:04X}  openmsx {ry[n]:04X}" for n in rx if rx[n] != ry[n]]
    bx, by = x.bancos(), y.bancos()
    if bx != by:
        s.append(f"bancos: placa {bx}  openmsx {by}")
    ini, n = num(a.get("endereco", 0xC000)), num(a.get("tamanho", 0x1000), 0x4000)
    if ini + n > 0x10000:
        raise Erro("Faixa inválida")
    dx, dy = x.ler(ini, n), y.ler(ini, n)
    dif = [i for i in range(n) if dx[i] != dy[i]]
    grupos = []
    for i in dif:
        if grupos and i - grupos[-1][1] <= 4:
            grupos[-1][1] = i
        else:
            grupos.append([i, i])
    for i, f in grupos[:40]:
        f = min(f, i + 15)
        s.append(f"{ini + i:04X}h{simbolo(ini + i)}: placa {dx[i:f + 1].hex(' ')}  openmsx {dy[i:f + 1].hex(' ')}")
    s.append(f"memória {ini:04X}h a {ini + n - 1:04X}h: {len(dif)} bytes diferentes em {len(grupos)} trechos")
    return "\n".join(s)


T, I, B = {"type": "string"}, {"type": "integer"}, {"type": "boolean"}
ALVO = {"type": "string", "enum": ["placa", "openmsx"], "description": "placa = MSX real (padrão)"}
END = {"type": "string", "description": 'como "C000h", "0xC000" ou um símbolo'}
# nome: (função, descrição, parâmetros, obrigatórios, só leitura)
FERRAMENTAS = {
    "estado": (lambda a: situacao(alvo(a), alvo(a).estado()), "Diz se o programa roda ou parou; parado, mostra registradores e código.", {}, [], True),
    "breakpoint": (breakpoint_, "Põe ou remove um breakpoint, no começo de uma instrução.", {"endereco": END, "banco": dict(I, description="só quando este banco de 8 KB da ROM estiver no endereço"), "remover": B}, ["endereco"], False),
    "breakpoints": (breakpoints, "Lista os breakpoints.", {}, [], True),
    "parar_no_reset": (parar_no_reset, "Placa: guarda os breakpoints atuais e mais este para o próximo reset do MSX. Serve para parar no INIT da ROM, cujo endereço está nos bytes 2 e 3 dela.", {"endereco": END}, ["endereco"], False),
    "continuar": (continuar, "Solta o programa e espera a próxima parada. Se já estiver rodando, só espera.", {"segundos": {"type": "number", "description": "espera máxima; padrão 5"}}, [], False),
    "passo": (passo, "Executa uma ou mais instruções.", {"vezes": I, "por_cima": dict(B, description="não entra em CALL")}, [], False),
    "registrador": (registrador, "Muda um registrador (PC, SP, AF, BC, DE, HL, IX, IY, AF', BC', DE', HL').", {"nome": T, "valor": T}, ["nome", "valor"], False),
    "ler_memoria": (ler_memoria, "Lê a memória como o Z80 a vê agora.", {"endereco": END, "tamanho": dict(I, description="até 4096; padrão 64")}, ["endereco"], True),
    "escrever_memoria": (escrever_memoria, "Escreve na memória. No cartucho, escrever troca bancos.", {"endereco": END, "dados": dict(T, description="hexadecimal")}, ["endereco", "dados"], False),
    "desmontar": (lambda a: alvo(a).listagem(num(a["endereco"]), max(1, num(a.get("linhas", 16), 200))), "Desmonta código.", {"endereco": END, "linhas": I}, ["endereco"], True),
    "porta": (porta, "Lê uma porta de E/S ou, com dados, escreve nela. Ler pode ter efeito: a porta 99h limpa a interrupção do VDP.", {"porta": T, "tamanho": I, "dados": dict(T, description="hexadecimal")}, ["porta"], False),
    "simbolos": (simbolos, "Carrega os símbolos de um .map do SDCC e, se houver ao lado, os static do .sym.", {"map": T}, ["map"], True),
    "abrir_openmsx": (abrir_openmsx, "Abre o openMSX com a mesma ROM e para no INIT dela.", {"rom": T, "tipo": dict(T, description="mapper; padrão Yamanooto"), "maquina": dict(T, description="padrão C-BIOS_MSX2+"), "extensoes": {"type": "array", "items": T, "description": 'extensões do openMSX, como ["gfx9000"] para jogos com V9990'}, "parar_no_init": B, "oculto": B}, ["rom"], False),
    "comparar": (comparar, "Com os dois parados no mesmo ponto, compara registradores, bancos e memória. Contadores de tempo, pilha antiga e RAM não iniciada podem diferir sem ser defeito.", {"endereco": END, "tamanho": dict(I, description="até 16384; padrão 4096")}, [], True),
}
SEM_ALVO = ("simbolos", "parar_no_reset", "abrir_openmsx", "comparar")


def lista():
    return [{"name": n, "description": d, "inputSchema": {"type": "object", "properties": p if n in SEM_ALVO else dict(p, alvo=ALVO),
             "required": o}, "annotations": {"readOnlyHint": r, "destructiveHint": False}} for n, (_, d, p, o, r) in FERRAMENTAS.items()]


def chamar(q):
    n, a = q.get("name"), q.get("arguments") or {}
    try:
        if n not in FERRAMENTAS:
            raise Erro(f"Ferramenta desconhecida: {n}")
        falta = [k for k in FERRAMENTAS[n][3] if k not in a]
        if falta:
            raise Erro("Faltou: " + ", ".join(falta))
        return {"content": [{"type": "text", "text": FERRAMENTAS[n][0](a)}]}
    except (Erro, OSError, ValueError, TypeError, AttributeError) as e:
        return {"content": [{"type": "text", "text": str(e)}], "isError": True}


def responder(q):
    m = q.get("method")
    if m == "initialize":
        v = (q.get("params") or {}).get("protocolVersion")
        return {"result": {"protocolVersion": v if v in VERSOES else VERSOES[0], "capabilities": {"tools": {}},
                           "serverInfo": {"name": "depurador-msx", "version": "0.1.0"}, "instructions": AJUDA}}
    if m == "ping":
        return {"result": {}}
    if m == "tools/list":
        return {"result": {"tools": lista()}}
    if m == "tools/call":
        return {"result": chamar(q.get("params") or {})}
    return {"error": {"code": -32601, "message": f"Método desconhecido: {m}"}}


def main():
    try:
        for l in sys.stdin:
            if not l.strip():
                continue
            try:
                q = json.loads(l)
                r = None if q.get("id") is None else dict(responder(q), id=q["id"])
            except (ValueError, AttributeError):
                r = {"id": None, "error": {"code": -32700, "message": "JSON inválido"}}
            if r:
                print(json.dumps(dict(r, jsonrpc="2.0"), ensure_ascii=False), flush=True)
    finally:
        for t in alvos.values():
            t.fechar()


if __name__ == "__main__":
    main()
