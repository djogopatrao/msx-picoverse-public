"""Desmontador mínimo do Z80: texto, tamanho e destino de cada instrução."""
R = "B C D E H L (HL) A".split()
RP = "BC DE HL SP".split()
CC = "NZ Z NC C PO PE P M".split()
ALU = ["ADD A,", "ADC A,", "SUB ", "SBC A,", "AND ", "XOR ", "OR ", "CP "]
ROT = "RLC RRC RL RR SLA SRA SLL SRL".split()
ED = {0x47: "LD I,A", 0x4F: "LD R,A", 0x57: "LD A,I", 0x5F: "LD A,R", 0x67: "RRD", 0x6F: "RLD"}
BLOCO = [["LDI", "CPI", "INI", "OUTI"], ["LDD", "CPD", "IND", "OUTD"],
         ["LDIR", "CPIR", "INIR", "OTIR"], ["LDDR", "CPDR", "INDR", "OTDR"]]


def desmontar(pc, m):
    """m: ao menos 4 bytes a partir de pc. Devolve (texto, tamanho, tipo, condição, alvo).
    tipo: None, 'jp', 'call', 'ret', 'jp(rr)', 'djnz' ou 'halt'."""
    i, ix = 0, None
    if m[0] in (0xDD, 0xFD):
        if m[1] in (0xDD, 0xFD, 0xED):
            return "NOP*", 1, None, None, None
        ix, i = ("IX", "IY")[m[0] == 0xFD], 1
    op = m[i]
    i += 1
    r, rp = list(R), list(RP)
    if ix:
        rp[2] = ix

    def desl():
        nonlocal i
        d = m[i] - 256 if m[i] > 127 else m[i]
        i += 1
        return f"({ix}{d:+d})"

    def byte():
        nonlocal i
        i += 1
        return m[i - 1]

    def palavra():
        nonlocal i
        i += 2
        return m[i - 2] | m[i - 1] << 8

    def fim(t, tipo=None, cond=None, alvo=None):
        return t, i, tipo, cond, alvo

    x, y, z = op >> 6, op >> 3 & 7, op & 7
    if op == 0xCB:
        if ix:
            mem = desl()
            op = byte()
        else:
            op = byte()
            mem = r[op & 7]
        x, y, z = op >> 6, op >> 3 & 7, op & 7
        t = f"{ROT[y]} {mem}" if x == 0 else f"{('BIT', 'RES', 'SET')[x - 1]} {y},{mem}"
        return fim(t + (f",{R[z]}" if ix and x != 1 and z != 6 else ""))
    if op == 0xED:
        op = byte()
        x, y, z = op >> 6, op >> 3 & 7, op & 7
        if x == 2 and y >= 4 and z < 4:
            return fim(BLOCO[y - 4][z])
        if x != 1:
            return fim("NOP*")
        if z == 0: return fim(f"IN {R[y]},(C)" if y != 6 else "IN (C)")
        if z == 1: return fim(f"OUT (C),{R[y] if y != 6 else 0}")
        if z == 2: return fim(f"{('SBC', 'ADC')[y & 1]} HL,{RP[y >> 1]}")
        if z == 3:
            n = f"({palavra():04X}h)"
            return fim(f"LD {RP[y >> 1]},{n}" if y & 1 else f"LD {n},{RP[y >> 1]}")
        if z == 4: return fim("NEG")
        if z == 5: return fim("RETI" if y == 1 else "RETN", "ret")
        if z == 6: return fim(f"IM {(0, 0, 1, 2)[y & 3]}")
        return fim(ED.get(op, "NOP*"))
    # (IX+d) entra no lugar de (HL); aí H e L ficam como são
    if ix:
        usa_mem = (x == 1 and op != 0x76 and 6 in (y, z)) or (x == 2 and z == 6) or op in (0x34, 0x35, 0x36)
        if usa_mem:
            r[6] = desl()
        else:
            r[4], r[5] = ix + "H", ix + "L"
    if x == 0:
        if z == 0:
            if y == 0: return fim("NOP")
            if y == 1: return fim("EX AF,AF'")
            e = byte()
            alvo = (pc + i + (e - 256 if e > 127 else e)) & 0xFFFF
            if y == 2: return fim(f"DJNZ {alvo:04X}h", "djnz", None, alvo)
            if y == 3: return fim(f"JR {alvo:04X}h", "jp", None, alvo)
            return fim(f"JR {CC[y - 4]},{alvo:04X}h", "jp", y - 4, alvo)
        if z == 1: return fim(f"ADD {rp[2]},{rp[y >> 1]}" if y & 1 else f"LD {rp[y >> 1]},{palavra():04X}h")
        if z == 2:
            if y < 4: return fim(("LD (BC),A", "LD A,(BC)", "LD (DE),A", "LD A,(DE)")[y])
            n = f"({palavra():04X}h)"
            return fim((f"LD {n},{rp[2]}", f"LD {rp[2]},{n}", f"LD {n},A", f"LD A,{n}")[y - 4])
        if z == 3: return fim(f"{('INC', 'DEC')[y & 1]} {rp[y >> 1]}")
        if z == 4: return fim(f"INC {r[y]}")
        if z == 5: return fim(f"DEC {r[y]}")
        if z == 6: return fim(f"LD {r[y]},{byte():02X}h")
        return fim(("RLCA", "RRCA", "RLA", "RRA", "DAA", "CPL", "SCF", "CCF")[y])
    if x == 1:
        return fim("HALT", "halt") if op == 0x76 else fim(f"LD {r[y]},{r[z]}")
    if x == 2:
        return fim(ALU[y] + r[z])
    if z == 0: return fim(f"RET {CC[y]}", "ret", y)
    if z == 1:
        if not y & 1: return fim(f"POP {(rp[:3] + ['AF'])[y >> 1]}")
        if y == 1: return fim("RET", "ret")
        if y == 3: return fim("EXX")
        return fim(f"JP ({rp[2]})", "jp(rr)", None, rp[2]) if y == 5 else fim(f"LD SP,{rp[2]}")
    if z == 2:
        a = palavra()
        return fim(f"JP {CC[y]},{a:04X}h", "jp", y, a)
    if z == 3:
        if y == 0:
            a = palavra()
            return fim(f"JP {a:04X}h", "jp", None, a)
        if y == 2: return fim(f"OUT ({byte():02X}h),A")
        if y == 3: return fim(f"IN A,({byte():02X}h)")
        return fim({4: f"EX (SP),{rp[2]}", 5: "EX DE,HL", 6: "DI", 7: "EI"}[y])
    if z == 4:
        a = palavra()
        return fim(f"CALL {CC[y]},{a:04X}h", "call", y, a)
    if z == 5:
        if not y & 1: return fim(f"PUSH {(rp[:3] + ['AF'])[y >> 1]}")
        a = palavra()
        return fim(f"CALL {a:04X}h", "call", None, a)
    if z == 6: return fim(f"{ALU[y]}{byte():02X}h")
    return fim(f"RST {y * 8:02X}h", "call", None, y * 8)


def vale(cond, f):
    """A condição (índice de CC) é verdadeira com as flags f?"""
    return cond is None or bool(f & (0x40, 0x01, 0x04, 0x80)[cond >> 1]) == bool(cond & 1)
