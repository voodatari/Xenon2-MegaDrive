#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Imagen reubicada del juego con la distribución de memoria de la Mega Drive.

El código residente se queda en $400 (ROM). Lo que el juego usa como RAM se mueve a la RAM de la consola:

  - Amiga $0000-$0E0C (vectores y variables)            -> $FF8000 + dirección (se llega con abs.w: $8xxx.w)
  - islas de variables sueltas del residente             -> huecos de la ventana $FF8000-$FFFFFF (abs.w)
  - Amiga $3BCAC-$435FC (copia del mapa, objetos, pila)  -> $FF00AC (mismo byte bajo)
  - mapa de trabajo (lo que el módulo copia a $80000-n)  -> un bloque en la ventana alta
  - cabecera del módulo (+0..+$3F, con +4 escribible)    -> copia en RAM; los saltos del residente a la cabecera
                                                            van a trampolines `jmp` en RAM que se rellenan al cargar
  - islas de variables dentro de cada módulo             -> una zona común de RAM (solo hay un módulo activo)

Cada módulo va entero a su sitio en la ROM a partir de $80000; la zona vieja $40000-$7FFFF queda vacía (en el banco,
envenenada). Se cambian: los campos de dirección de las instrucciones (abs.w, abs.l, inmediatos que son punteros), las
lecturas relativas al PC de variables movidas (pasan a abs.w, misma longitud y ciclos) y los punteros guardados en los
datos que el banco ha visto leer (bit A_PTR de los mapas de accesos), con sus tablas completas (complete_tables).

Salida (solo en out/md/, nunca en el repo): rom_banco.bin (imagen para el banco, sin cabecera de Mega Drive) y
mapa_banco.txt (órdenes para banco.exe --modo md), más informe_reubicacion.txt.

uso: python -I md/gen/reubicar.py --assets DIR --accesos DIR_DE_MAPAS [--out out/md]
"""
import argparse
import collections
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(HERE))
import reensamblar as R  # noqa: E402
import recomp  # noqa: E402

# ----------------------------------------------------------------------------------------------------------------
# Distribución

SHADOW = 0xFF8000            # ventana alta de la RAM: la alcanza abs.w ($8000-$FFFF con extensión de signo)
LOW_END = 0xE0C              # Amiga $0-$E0C entera a SHADOW + dirección
BLOCK_LO, BLOCK_HI = 0x3BCAC, 0x435FC
# El byte bajo de cada dirección del bloque se conserva: el juego usa a veces la dirección de un objeto como número
# (nivel 2, $561BC: add.w a0,d0 para elegir un desplazamiento al azar).
BLOCK_DST = 0xFF0000 | (BLOCK_LO & 0xFF)
MAP_SIZE = 12360             # el mayor mapa de trabajo (nivel 2: $7CFB8-$80000)
MAP_END_AMIGA = 0x80000
MOD_BASE, MOD_END = 0x54E00, 0x80000
HDR_LEN = 0x40
ROM_MOD_START = 0x80000      # primer módulo en la ROM
ROM_ALIGN = 0x100
HEADER_ENTRIES = (0x0C, 0x10, 0x18, 0x20, 0x24, 0x2C)   # bra.w de la cabecera de los niveles
SHOP = "level6"              # la tienda no tiene cabecera: se entra en $54E00
JMP_CYCLES = 12              # jmp abs.l: lo que el banco devuelve al pasar por un trampolín
SECTOR_BUFFER = (0x49600, 0x49800)   # sector 0 (comprobación del disco): se lee a un búfer de RAM
SCREENS = (0x44000, 0x54E00)
# El motor de sonido ($19F9E-$1BB80) guarda sus variables repartidas por su propia zona y las alcanza con
# `lea $19F9E(pc),a3` + desplazamiento: la zona entera es una isla (en la consola el motor se sustituirá).
SOUND = (0x19F9E, 0x1BB80)
# La tienda trae su propio reproductor de música, con el mismo estilo: `lea $6476E(pc),a3` + desplazamiento hacia sus
# registros de canal, mezclados con el código ($6476E-$64D4C) y detrás (hasta $650DA, donde empieza la canción, que
# solo se lee y se alcanza con `lea $650DA(pc)`). La zona entera se copia a la RAM, pero el código se sigue ejecutando
# en la ROM: los saltos van a la ROM y las bases `lea $6476E(pc)` pasan a abs.w hacia la copia. En la consola se
# sustituirá.
MODULE_WHOLE_ISLANDS = {"level6": [(0x6476E, 0x650DA)]}
MODULE_SECTOR = {"level1": 11, "level2": 250, "level3": 514, "level4": 799, "level5": 1154, "level6": 1476}
A_W, A_R, A_P, A_X, A_L, A_PTR, A_I = 1, 2, 4, 8, 16, 32, 64
READ_ONLY_OPS = {"tst", "cmp", "cmpi", "cmpa", "cmpm", "btst", "lea", "pea", "jsr", "jmp", "chk", "movem_to_reg",
                 "move_to_sr", "move_to_ccr"}
# Instrucciones que leen números largos de los datos (no punteros), revisadas a mano en informe_reubicacion.txt.
NOT_POINTER_PCS = {
    ("game", 0x1B1C8),   # longitud de cada muestra de sonido ($1BB80)
    ("game", 0x1B23E),   # lo mismo, otra pasada
    ("game", 0x3044),    # máscaras de colisión (and.l con $433AC)
    ("game", 0x6E7E),    # intercambio de turno de 2 jugadores: copia en bloque
    ("game", 0x6EB0),    # idem (mapa)
    ("game", 0x8520),    # movem.l $86B2,d0-d7: registros de datos guardados
    ("*", 0x7A7C),       # colores de la cabecera de nivel ($0300 $0410)
    ("level1", 0x566C4), ("level2", 0x5707A), ("level3", 0x5700A), ("level4", 0x572F4),
    ("level5", 0x57606),  # copia del mapa del nivel a lo alto de la memoria
    ("level2", 0x56B3E), ("level3", 0x56B6A), ("level4", 0x570D6),  # números de tile ($8805880F...)
    ("level1", 0x55456),  # pareja de tiles $0000,$8821 que se pinta en el mapa
}
# Inmediatos que caen en una zona movida pero son números (revisados a mano).
IMM_NOT_POINTER = set()
# Constantes que son una diferencia entre dos direcciones: el residente pasa de su tabla de colores en $7012 a los
# registros COLORxx sumando $DF816E (= $DFF180 - $7012) y vuelve restándolo. Se recalculan con la tabla movida.
DIFF_CONSTANTS = {0xDF816E: (0xDFF180, 0x7012), 0xFFFF7900: (0x4B800, 0x53F00)}
CUSTOM_LO = 0xDFF000
HW_SIZE = 0x220              # registros del Amiga en RAM: $200 de chips propios + 2 x 16 de las CIA
# Marcador: las líneas 192-199 de las dos pantallas. El juego las escribe con la CPU, a la vez y con lo mismo en las dos
# (mover, AND, OR), y nada más las toca en el juego. En la consola no hay pantallas en memoria: las dos van al mismo búfer
# de la RAM (8 líneas x 4 planos x 40 bytes, y una de sobra) que el controlador lleva al plano window. La puntuación pasa de una
# pantalla a la otra restando $8700 (adda.l #$FFFF7900): esa diferencia pasa a 0.
# Una línea más (la 200, fuera de la imagen): la rutina de los iconos ($176E) escribe 8 líneas desde la 193.
HUD_RANGES = ((0x4B800, 0x4BDA0), (0x53F00, 0x544A0))
HUD_SIZE = 0x5A0
# Excepción: $95F4/$9618 guardan en $4FA las líneas del marcador de la pantalla 2 y las devuelven a las dos al quitar un
# mensaje (menús, cambio de turno). Esos mensajes se dibujan con punteros a pantalla, que no van al búfer del marcador:
# estas copias siguen siendo copias de pantalla (en la consola no pintan nada; el búfer del marcador no se toca).
HUD_KEEP_SCREEN = {("game", 0x9600), ("game", 0x9624), ("game", 0x962A)}
# Fin del nivel 5: su código marca como vacías las dos tablas de sucesos escribiendo $FFFF en su primera palabra
# (move.w #$FFFF,abs.l). En la consola las tablas están en ROM: la instrucción pasa a cambiar la palabra baja del puntero
# de la cabecera (en RAM) para que apunte al $FFFF que ya cierra esa misma tabla. (módulo, pc) -> desplazamiento en la
# cabecera del puntero a la tabla; las entradas miden 14 bytes ($3584, $35C2).
TERMINATOR_PATCHES = {("level5", 0x55C1C): 0x14, ("level5", 0x55C24): 0x38}
EVENT_STRIDE = 14


def merge_ranges(addrs, gap):
    out = []
    for a in sorted(addrs):
        if out and a <= out[-1][1] + gap:
            out[-1][1] = max(out[-1][1], a + 1)
        else:
            out.append([a, a + 1])
    return [tuple(r) for r in out]


def load_access_maps(d):
    """Mapas de accesos del banco (OR de todas las partidas) y, para cada posible puntero, la instrucción que lo leyó."""
    import array
    d = Path(d)
    game = bytearray(0x80000)
    game_pc = {}
    mods = collections.defaultdict(lambda: bytearray(MOD_END - MOD_BASE))
    mods_pc = collections.defaultdict(dict)

    def merge(dst, b):
        for i, v in enumerate(b):
            if v:
                dst[i] |= v

    def merge_pc(dst, raw):
        a = array.array("I")
        a.frombytes(raw)
        if sys.byteorder != "little":
            a.byteswap()
        for i, v in enumerate(a):
            if v:
                dst.setdefault(i, v)

    for f in d.iterdir():
        parts = f.name.split(".")
        if f.name.endswith(".acc"):
            merge(game, f.read_bytes())
        elif f.name.endswith(".acc.pc"):
            merge_pc(game_pc, f.read_bytes())
        elif len(parts) >= 3 and parts[-2] == "acc" and parts[-1].startswith("m"):
            merge(mods[int(parts[-1][1:])], f.read_bytes())
        elif len(parts) >= 4 and parts[-1] == "pc" and parts[-3] == "acc" and parts[-2].startswith("m"):
            merge_pc(mods_pc[int(parts[-2][1:])], f.read_bytes())
    return game, mods, game_pc, mods_pc


def load_code_reads(d):
    """[(sector o -1, pc, lo, hi, tipo)] de las instrucciones que leen código como dato (rangos "C" del banco) o que
    se pasan de $80000 y leen el espejo de la memoria de chip (rangos "M")."""
    out = set()
    for f in Path(d).glob("*.acc.rangos"):
        for line in f.read_text(encoding="ascii").splitlines():
            m, pc, k, lo, hi = line.split()
            if k in ("C", "M"):
                out.add((int(m), int(pc, 16), int(lo, 16), int(hi, 16), k))
    return sorted(out)


def load_pc_ranges(d):
    """{sector o -1: [(pc, tipo, lo, hi_incluido)]} de todos los .acc.rangos."""
    out = collections.defaultdict(set)
    for f in Path(d).glob("*.acc.rangos"):
        for line in f.read_text(encoding="ascii").splitlines():
            m, pc, k, lo, hi = line.split()
            if k in ("R", "W"):           # "C": código leído como dato (ver code_reads)
                out[int(m)].add((int(pc, 16), k, int(lo, 16), int(hi, 16)))
    return out


CLOSE_MAX = 1024   # una instrucción que recorre más que esto es genérica (intérprete de guiones, copias, textos)


def close_islands(islands, ranges, lo_lim, hi_lim, skip_pcs=()):
    """Amplía las islas: si una instrucción toca una isla, todo lo que esa instrucción toca va con ella (una tabla de la
    que se escribe un byte se lee entera). Devuelve (islas, [(pc, lo, hi) que han ampliado])."""
    isl = [list(r) for r in islands]
    grew = []
    changed = True
    while changed:
        changed = False
        for pc, k, lo, hi in ranges:
            if pc in skip_pcs or lo < lo_lim or hi >= hi_lim or hi + 1 - lo > CLOSE_MAX:
                continue
            for r in isl:
                if lo < r[1] and hi >= r[0]:
                    if lo < r[0] or hi + 1 > r[1]:
                        isl.append([lo, hi + 1])
                        grew.append((pc, lo, hi + 1))
                        changed = True
                    break
            if changed:
                isl = [list(x) for x in merge_ranges_pairs(isl)]
                break
    return [tuple(r) for r in isl], grew


EXTEND_MAX = 256  # hasta dónde se busca el principio (la dirección a la que apunta el código) y el final de un dato


def extend_islands(islands, targets, acc, base, code, lo_lim, hi_lim, end_marks=frozenset()):
    """Una isla es lo que se ha visto escribir, pero el dato que la contiene empieza antes (una cadena de la que se
    cambia una letra, un registro del que se escribe un campo con `lea base,a1` + desplazamiento) y sigue después:
    se amplía hacia atrás hasta la dirección más cercana a la que apunta el código y hacia delante mientras los bytes
    se lean o escriban, sin entrar nunca en código. Devuelve (islas, [(lo, hi, nuevo_lo, nuevo_hi)])."""
    tl = sorted(targets)
    import bisect
    out, grew = [], []
    for lo, hi in islands:
        nlo, nhi = lo, hi
        i = bisect.bisect_left(tl, lo) - 1
        if i >= 0 and lo - tl[i] <= EXTEND_MAX and tl[i] >= lo_lim and \
                not any(a in code for a in range(tl[i], lo)):
            nlo = tl[i]
            # si esa dirección es también el final de la tabla de delante (cmpi.l #$8836,$7DD6.w tras recorrer
            # $8746+$28*n), la tabla entera va con ella
            while nlo in end_marks and i > 0 and nlo - tl[i - 1] <= 4 * EXTEND_MAX and tl[i - 1] >= lo_lim and \
                    not any(a in code for a in range(tl[i - 1], nlo)):
                i -= 1
                nlo = tl[i]
        while nhi < hi_lim and nhi - hi < EXTEND_MAX and nhi not in code and 0 <= nhi - base < len(acc) and \
                acc[nhi - base] & (A_R | A_W) and nhi not in targets:   # otro dato empieza aquí
            nhi += 1
        if (nlo, nhi) != (lo, hi):
            grew.append((lo, hi, nlo, nhi))
        out.append((nlo, nhi))
    return [tuple(r) for r in merge_ranges_pairs(out)], grew


def data_ptr_values(img, acc, base, code):
    """Valores de los posibles punteros guardados en los datos (bit A_PTR) que caen dentro de la imagen."""
    out = set()
    for i, v in enumerate(acc):
        a = base + i
        if v & A_PTR and a not in code and img.base <= a < img.end - 3:
            o = a - img.base
            t = int.from_bytes(img.data[o:o + 4], "big") & 0xFFFFFF
            if img.base <= t < img.end:
                out.add(t)
    return out


TABLE_GAP = 16              # entre un puntero de una tabla y el siguiente (el final de una animación son 14 bytes)


def complete_tables(img, acc, base, code, refs, routines, not_ptr):
    """Las partidas no leen todas las entradas de las tablas de punteros de un módulo (animaciones, saltos por número de
    objeto, trayectorias, textos): sin reubicar, el juego lee o salta a la dirección del Amiga. Desde cada puntero
    confirmado (bit A_PTR), o al que apunta el código (refs) u otro puntero, se sigue la tabla mientras haya largos que
    apunten al módulo o a una rutina del residente (routines; esos no cambian, pero están en las mismas tablas).
    not_ptr: largos leídos como punteros que no lo son. Marca A_PTR en acc y devuelve ([(dir, valor)] añadidos que apuntan al
    módulo, [(dir, valor)] parecidos sin tabla)."""
    known = {base + i for i, v in enumerate(acc) if v & A_PTR and base + i not in code and base + i < img.end - 3
             and base + i not in not_ptr}

    def long_at(a):
        return int.from_bytes(img.data[a - img.base:a - img.base + 4], "big")

    def is_pointer(v):
        # (un $0006 o $0007 seguido de una palabra pequeña son dos números: coordenadas, tiempos)
        return v in routines or img.base + HDR_LEN <= v < img.end and (v < 0x60000 or v & 0xFFFF >= 0x60)

    cand = {}
    for a in range(img.base + (HDR_LEN if img.name != SHOP else 0), img.end - 3, 2):
        # (lo que las partidas han leído, y nunca como puntero, son números: coordenadas como 7, -17 = $0007FFEF)
        if any(v & A_R for v in acc[a - base:a - base + 4]):
            continue
        if a not in known and not any(b in code for b in range(a, a + 4)) and is_pointer(long_at(a)):
            cand[a] = long_at(a)
    added = []
    work = sorted(a for a in known if is_pointer(long_at(a) & 0xFFFFFF))
    taken = set(known)
    targets = {long_at(a) & 0xFFFFFF for a in work} | set(refs)
    module = lambda v: img.base <= v < img.end

    def take(a):
        if a in cand and not any(b in taken for b in range(a - 2, a + 4, 2)):
            taken.add(a)
            added.append((a, cand[a]))
            work.append(a)

    for a in sorted(targets):
        take(a)
    while work:
        k = work.pop()
        for d in range(4, TABLE_GAP + 1, 2):
            take(k + d)
            take(k - d)
        take(long_at(k) & 0xFFFFFF)
    for a, _ in added:
        acc[a - base] |= A_PTR
    return (sorted(x for x in added if module(x[1])),
            sorted((a, v) for a, v in cand.items() if a not in taken and module(v)))


def merge_ranges_pairs(rs):
    out = []
    for lo, hi in sorted(rs):
        if out and lo <= out[-1][1]:
            out[-1][1] = max(out[-1][1], hi)
        else:
            out.append([lo, hi])
    return out


class Field:
    __slots__ = ("pc", "off", "n", "val", "cls", "op", "is_dst", "dst_kind", "dst_val")

    def __init__(self, pc, off, n, val, cls, op, is_dst, dst_kind, dst_val=None):
        self.pc, self.off, self.n, self.val, self.cls = pc, off, n, val, cls
        self.op, self.is_dst, self.dst_kind, self.dst_val = op, is_dst, dst_kind, dst_val


def collect_fields(img, mod, trusted):
    out = []
    for a in sorted(mod.code):
        if a not in trusted:
            continue
        d, _ = mod.code[a]
        R._fields.clear()
        ins = recomp.decode_operands(img, a, d.length)
        for e, is_dst in ((ins.src, False), (ins.dst, True)):
            if e is None or id(e) not in R._fields:
                continue
            off, n = R._fields[id(e)]
            dk = ins.dst.kind if ins.dst is not None else None
            if e.kind == "absw":
                out.append(Field(a, off, 2, e.val & 0xFFFFFF, "abs", ins.op, is_dst, dk))
            elif e.kind == "absl":
                out.append(Field(a, off, 4, e.val & 0xFFFFFFFF, "abs", ins.op, is_dst, dk))
            elif e.kind == "imm" and n == 4 and ins.op not in ("andi", "ori", "eori"):
                dv = ins.dst.val & 0xFFFFFF if ins.dst is not None and ins.dst.kind in ("absw", "absl") else None
                out.append(Field(a, off, 4, e.val & 0xFFFFFFFF, "imm", ins.op, is_dst, dk, dv))
            elif e.kind in ("pcd", "pcx"):
                out.append(Field(a, off, n, e.val & 0xFFFFFF, e.kind, ins.op, is_dst, dk))
    return out


class Layout:
    """Reparto de la RAM y traducción de direcciones del Amiga."""

    def __init__(self, game_islands, mod_islands, mod_rom_base, mod_end, game_code=frozenset(), mod_code=None,
                 hw=False):
        self.report = []
        self.game_code = game_code
        self.mod_code = mod_code or {}
        self.shadow_used = [(SHADOW, SHADOW + LOW_END)]
        self.game_islands = {}          # (lo, hi) -> destino
        cur = SHADOW + LOW_END
        cur = (cur + 1) & ~1
        for lo, hi in game_islands:
            self.game_islands[(lo, hi)] = cur
            cur = (cur + (hi - lo) + 1) & ~1
        # El mapa de trabajo acaba justo en el final de la RAM: el bus de la Mega Drive tiene 24 bits y lo que se lee
        # pasado $FFFFFF es $000000, la ROM, donde está el código residente en las mismas direcciones que en el Amiga.
        # Así las lecturas que se salen del mapa (nivel 3, $5636A) leen lo mismo que en el Amiga (espejo de 512 KB).
        self.map_dst = 0x1000000 - MAP_SIZE
        self.map_end_dst = 0x1000000
        self.hdr_dst = cur
        cur += HDR_LEN
        self.thunk_dst = cur
        self.thunk_slots = [0x00] + list(HEADER_ENTRIES)
        cur += 6 * len(self.thunk_slots)
        self.mod_ram = cur
        self.mod_islands = {}           # nombre -> {(lo, hi): destino}
        biggest = 0
        for name, isl in mod_islands.items():
            c = cur
            m = {}
            for lo, hi in isl:
                m[(lo, hi)] = c
                c = (c + (hi - lo) + 1) & ~1
            self.mod_islands[name] = m
            biggest = max(biggest, c - cur)
        cur += biggest
        cur = (cur + 1) & ~1
        # Registros del hardware del Amiga en RAM (solo la ROM de la consola): $DFF000-$DFF1FF en orden, y los 16
        # registros de cada CIA (CIA-A en los impares $BFExxx, CIA-B en los pares $BFDxxx) compactados detrás.
        self.hw = hw
        self.hw_dst = None
        if hw:
            self.hw_dst = cur
            cur += HW_SIZE
        self.hud_dst = None
        if hw:
            self.hud_dst = cur
            cur += HUD_SIZE
        self.free_lo = cur
        self.free_hi = self.map_dst
        if self.free_lo > self.free_hi:
            raise SystemExit("la RAM alta no alcanza")
        self.mod_rom_base = mod_rom_base
        self.mod_end = mod_end

    def thunk_for(self, slot):
        return self.thunk_dst + 6 * self.thunk_slots.index(slot)

    def ram_ranges(self, name=None):
        """[(amiga_lo, amiga_hi, destino)] de todo lo que va a la RAM."""
        r = [(0, LOW_END, SHADOW), (BLOCK_LO, BLOCK_HI, BLOCK_DST)]
        r += [(lo, hi, d) for (lo, hi), d in self.game_islands.items()]
        if name:
            r += [(lo, hi, d) for (lo, hi), d in self.mod_islands[name].items()]
            r.append((MOD_BASE, MOD_BASE + HDR_LEN, self.hdr_dst))
        return r

    def hw_value(self, v):
        """Registro del hardware del Amiga -> su sitio en la RAM (None si no es un registro o no hay zona)."""
        if not self.hw:
            return None
        if CUSTOM_LO <= v < CUSTOM_LO + 0x200:
            return self.hw_dst + (v - CUSTOM_LO)
        if 0xBFE001 <= v <= 0xBFEF01 and (v & 0xFF) == 0x01:
            return self.hw_dst + 0x200 + ((v >> 8) & 15)
        if 0xBFD000 <= v <= 0xBFDF00 and (v & 0xFF) == 0x00:
            return self.hw_dst + 0x210 + ((v >> 8) & 15)
        return None

    def map_value(self, v, ctx, field=None):
        """Dirección nueva de la dirección del Amiga v (24 bits) vista desde la imagen ctx; None = sin cambio."""
        h = self.hw_value(v)
        if h is not None:
            return h
        if self.hud_dst is not None:
            for lo, hi in HUD_RANGES:
                if lo <= v < hi:
                    return self.hud_dst + (v - lo)
        if v < LOW_END:
            return SHADOW + v
        for (lo, hi), d in self.game_islands.items():
            if lo <= v < hi:
                # un salto o una dirección de rutina del residente (move.l #$19FAC,$2090.w) sigue yendo a la ROM: el
                # código de una isla (el motor de sonido) se ejecuta en la ROM con sus variables en la RAM; un lea
                # es la base de los datos y va a la RAM
                if (field is not None and field.op in ("jsr", "jmp")) or \
                        (v in self.game_code and (field is None or field.op not in ("lea", "pea"))):
                    return None
                return d + (v - lo)
        if BLOCK_LO <= v <= BLOCK_HI:            # el final ($435FC) es la cima de la pila
            return BLOCK_DST + (v - BLOCK_LO)
        if ctx != "game" and v == MAP_END_AMIGA:
            return self.map_end_dst
        if MOD_BASE <= v < MOD_END:
            if ctx == "game":
                off = v - MOD_BASE
                is_jump = field is not None and field.op in ("jsr", "jmp")
                if is_jump and off in self.thunk_slots:
                    return self.thunk_for(off)
                if off < HDR_LEN:
                    return self.hdr_dst + off
                self.report.append("residente %s apunta dentro del módulo: $%06X" % (
                    "$%06X" % field.pc if field else "(dato)", v))
                return None
            if v >= self.mod_end[ctx] and v != self.mod_end[ctx]:
                self.report.append("%s: dirección $%06X pasada del final del módulo" % (ctx, v))
                return None
            for (lo, hi), d in self.mod_islands[ctx].items():
                if lo <= v < hi:
                    # un salto o una dirección de rutina (move.l #rutina,$2090.w) va a la copia de la ROM; un lea
                    # es la base de los datos y va a la RAM
                    in_code = v in self.mod_code.get(ctx, ())
                    if (field is None and in_code) or (field is not None and field.op in ("jsr", "jmp")) or \
                            (field is not None and in_code and field.op not in ("lea", "pea")):
                        return self.mod_rom_base[ctx] + (v - MOD_BASE)
                    return d + (v - lo)
            off = v - MOD_BASE
            if off < HDR_LEN and off not in HEADER_ENTRIES and ctx != SHOP:
                return self.hdr_dst + off
            return self.mod_rom_base[ctx] + off
        if SECTOR_BUFFER[0] <= v < SECTOR_BUFFER[1]:
            return None
        return None


def imm_may_be_pointer(f):
    """Un inmediato de 32 bits que cae en una zona movida, ¿puede ser una dirección? Las sumas y restas de números
    pequeños (puntos, dinero: addi.l #$3E8,$xxx.w), el 0, los valores para los registros del hardware (módulos del
    blitter) y los números cargados en un registro de datos no lo son."""
    v = f.val & 0xFFFFFF
    if f.val == 0:
        return False
    if f.dst_val is not None and (f.dst_val >= 0xDFF000 or 0xBF0000 <= f.dst_val < 0xC00000):
        return False
    if v < LOW_END and (f.op in ("addi", "subi", "adda", "suba", "addq", "subq") or
                        (f.op == "move" and f.dst_kind == "dn")):
        return False
    return True


def long_value(old, nv):
    """Valor de 32 bits del puntero reubicado. La ventana alta se escribe $FFFF8xxx, igual que la deja un abs.w
    ($8xxx.w con extensión de signo), para que las comparaciones de punteros de 32 bits sigan dando lo mismo."""
    if nv == 0x1000000:          # final del mapa de trabajo = final de la RAM: el 68000 solo ve 24 bits
        return 0x01000000
    hi = old & 0xFF000000
    if hi == 0 and nv >= SHADOW:
        hi = 0xFF000000
    return hi | nv


def relocate_image(name, img, fields, layout, ptr_locs, base_out):
    """Bytes reubicados de la imagen. ptr_locs: direcciones (del Amiga) de punteros en datos."""
    data = bytearray(img.data)
    stats = collections.Counter()

    def put(addr, n, value):
        o = addr - img.base
        data[o:o + n] = value.to_bytes(n, "big")

    for f in fields:
        v24 = f.val & 0xFFFFFF
        if f.cls in ("pcd", "pcx"):
            nv = layout.map_value(v24, name, f)
            if nv is None or nv - v24 == base_out - img.base:
                continue   # el dato se mueve con el código: el desplazamiento sigue valiendo
            if f.cls == "pcx":
                layout.report.append("%s $%06X: lectura (d8,PC,Xn) de $%06X movida: no se puede convertir" % (
                    name, f.pc, v24))
                continue
            if not (SHADOW <= nv <= 0xFFFFFF):
                layout.report.append("%s $%06X: lectura relativa al PC de $%06X -> $%06X fuera de la ventana abs.w" % (
                    name, f.pc, v24, nv))
                continue
            op = (data[f.pc - img.base] << 8) | data[f.pc - img.base + 1]
            if op & 0x3F != 0x3A:
                layout.report.append("%s $%06X: relativo al PC sin el modo en los bits 0-5 (op %04X)" % (name, f.pc, op))
                continue
            put(f.pc, 2, (op & ~0x3F) | 0x38)
            put(f.pc + f.off, 2, nv & 0xFFFF)
            stats["pcrel->abs.w"] += 1
            continue
        if f.cls == "imm":
            if f.val in DIFF_CONSTANTS:
                target, base = DIFF_CONSTANTS[f.val]
                t, b = layout.map_value(target, "game"), layout.map_value(base, "game")
                t = target if t is None else long_value(0, t)      # sin traducir: se queda donde está
                b = base if b is None else long_value(0, b)
                put(f.pc + f.off, 4, (t - b) & 0xFFFFFFFF)
                stats["diferencia"] += 1
                continue
            if f.op == "cmpi" and f.dst_kind == "dn":
                continue
            if not imm_may_be_pointer(f):
                continue
            if (name, f.pc) in IMM_NOT_POINTER:
                continue
        if (name, f.pc) in HUD_KEEP_SCREEN and any(lo <= v24 < hi for lo, hi in HUD_RANGES):
            stats["pantalla sin marcador"] += 1
            continue
        nv = layout.map_value(v24, name, f)
        if nv is None:
            continue
        if f.n == 2:
            if not (SHADOW <= nv <= 0xFFFFFF):
                layout.report.append("%s $%06X: abs.w a $%06X -> $%06X no cabe en abs.w" % (name, f.pc, v24, nv))
                continue
            put(f.pc + f.off, 2, nv & 0xFFFF)
        else:
            put(f.pc + f.off, 4, long_value(f.val, nv))
        stats[f.cls + ("w" if f.n == 2 else "l")] += 1
    for loc in sorted(ptr_locs):
        o = loc - img.base
        if o < 0 or o + 4 > len(data):
            continue
        v = int.from_bytes(img.data[o:o + 4], "big")
        nv = layout.map_value(v & 0xFFFFFF, name)
        if nv is None:
            continue
        data[o:o + 4] = long_value(v, nv).to_bytes(4, "big")
        stats["puntero en datos"] += 1
    return data, stats


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", required=True)
    ap.add_argument("--accesos", required=True, help="carpeta con los .acc / .acc.mN del banco (modo amiga)")
    ap.add_argument("--out", default=str(ROOT / "out" / "md"))
    ap.add_argument("--consola", action="store_true",
                    help="registros del hardware del Amiga a RAM (ROM para la consola, con el controlador)")
    ap.add_argument("--original", action="store_true",
                    help="en el banco, las instrucciones que leen código como dato leen la imagen original")
    args = ap.parse_args()
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)

    imgs = recomp.load_images(args.assets)
    names = [m for m in recomp.MODULES if m in imgs and m != "intro"]
    mods = R.discover(imgs, names)
    acc_game, acc_mods, pc_game, pc_mods = load_access_maps(args.accesos)
    # Código de confianza: lo alcanzado desde las entradas conocidas siguiendo saltos y llamadas, más todo lo que el
    # banco vio ejecutar. Lo que solo encontró el barrido puede ser un dato que parece código: sus "campos" no se tocan.
    seeds = recomp.collect_seeds(imgs, "disk", str(R.SEEDS))

    sin_confirmar = set()

    def trust(n):
        m = recomp.Module(imgs[n], mods["game"].code if n != "game" else ())
        m.reach(seeds[n])
        t = set(m.code)
        x = acc_game if n == "game" else acc_mods.get(MODULE_SECTOR[n], b"")
        base = 0 if n == "game" else MOD_BASE
        for a in mods[n].code:
            i = a - base
            if 0 <= i < len(x) and x[i] & A_I:     # una instrucción empezó aquí (no basta con haber leído el byte)
                t.add(a)
        # Rutinas que el código de confianza guarda como puntero (move.l #rutina,6(a0): la rutina de un objeto) o que
        # los datos apuntan (bit A_PTR): si el barrido encontró una instrucción ahí y el banco no la vio leer como
        # dato, también es código (las partidas no pasan por todos los objetos de cada nivel). Hasta que no salga nada.
        sweep = mods[n].code
        dptr = data_ptr_values(imgs[n], x, base, set())
        def es_dato(v):
            i = v - base
            return 0 <= i < len(x) and (x[i] & A_R) and not (x[i] & A_I)
        nuevas = 0
        while True:
            cand = {v for v in (dptr | desde_modulos if n == "game" else dptr)
                    if v in sweep and v not in t and not es_dato(v)}
            for f in collect_fields(imgs[n], mods[n], t):
                v = f.val & 0xFFFFFF
                if f.cls == "imm" and f.op in ("move", "movea") and v in sweep and v not in t and not es_dato(v):
                    cand.add(v)
            if not cand:
                break
            antes = len(m.code)
            m.reach(cand)
            t |= set(m.code)
            nuevas += len(m.code) - antes
            for v in sorted(cand):
                sin_confirmar.add((n, v))
        return t, "%-7s instrucciones: %d descubiertas, %d de confianza (%d por punteros)" % (
            n, len(mods[n].code), len(t), nuevas)

    routines = set()
    desde_modulos = set()
    trusted, table_report = {}, []
    for n in names:
        trusted[n], resumen = trust(n)
        if n == "game":
            routines = {a for a in mods[n].code if LOW_END <= a < SOUND[0]}
        not_ptr = {MOD_BASE + i for i, pc in pc_mods.get(MODULE_SECTOR.get(n), {}).items()
                   if (n, pc) in NOT_POINTER_PCS or ("*", pc) in NOT_POINTER_PCS}
        while n != "game" and MODULE_SECTOR[n] in acc_mods:
            tb = set()
            for a in trusted[n]:
                tb.update(range(a, a + mods[n].code[a][0].length))
            refs = {f.val & 0xFFFFFF for f in collect_fields(imgs[n], mods[n], trusted[n])}
            added, rest = complete_tables(imgs[n], acc_mods[MODULE_SECTOR[n]], MOD_BASE, tb, refs, routines,
                                          not_ptr)
            table_report += ["%s $%06X=%08X" % (n, a, v) for a, v in added]
            if not added:
                last = max(a for a in trusted[n] if a < MOD_BASE + 0x4000)
                table_report += ["%s $%06X=%08X (sin tabla: no se toca)" % (n, a, v) for a, v in rest if a < last]
                break
            print("%-7s punteros añadidos al completar tablas: %d" % (n, len(added)))
            trusted[n], resumen = trust(n)          # las rutinas a las que apuntan también son código
        if n != "game":
            print(resumen)
        # Rutinas del residente a las que solo se llega desde este módulo (sus tablas, sus saltos)
        x = acc_mods.get(MODULE_SECTOR.get(n), b"")
        for i, v in enumerate(x):
            if v & A_PTR and MOD_BASE + i not in not_ptr and i + 4 <= len(imgs[n].data):
                desde_modulos.add(int.from_bytes(imgs[n].data[i:i + 4], "big") & 0xFFFFFF)
        if n != "game":
            desde_modulos |= {f.val & 0xFFFFFF for f in collect_fields(imgs[n], mods[n], trusted[n])
                              if f.op in ("jsr", "jmp") or f.cls == "imm" and f.op in ("move", "movea")}
    trusted["game"], resumen = trust("game")
    print(resumen)
    for n, v in sorted(sin_confirmar):
        print("%-7s rutina apuntada sin confirmar: $%06X" % (n, v))
    fields = {n: collect_fields(imgs[n], mods[n], trusted[n]) for n in names}
    if args.consola:
        # Una dirección del hardware del Amiga no se confunde con un dato: también se cambia en el código que solo
        # encontró el barrido (p. ej. $1A112 del motor de sonido, que las partidas no ejecutan). En la consola esas
        # direcciones son espejos del VDP o huecos y colgarían la máquina.
        def is_hw(v):
            v &= 0xFFFFFF
            return CUSTOM_LO <= v < CUSTOM_LO + 0x200 or 0xBFD000 <= v <= 0xBFEF01
        dead = (0x7104, 0x763A)   # bloque anti-traza muerto (ghidra-code-map.md, sección 6)
        for n in names:
            have = {(f.pc, f.off) for f in fields[n]}
            extra = [f for f in collect_fields(imgs[n], mods[n], set(mods[n].code))
                     if (f.pc, f.off) not in have and f.cls in ("abs", "imm") and is_hw(f.val)
                     and not (n == "game" and dead[0] <= f.pc < dead[1])]
            for f in extra:
                print("%s $%06X: dirección del hardware $%06X en código no confirmado: se cambia" % (n, f.pc, f.val))
            fields[n] += extra

    def code_bytes(n):
        s = set()
        for a, (d, _) in mods[n].code.items():
            if a in trusted[n]:
                s.update(range(a, a + d.length))
        return s

    code = {n: code_bytes(n) for n in names}

    # Islas de variables del residente: escrituras vistas en el banco más destinos de escritura en el código.
    written = set(a for a in range(LOW_END, BLOCK_LO) if acc_game[a] & A_W)
    for f in fields["game"]:
        if f.cls == "abs" and f.is_dst and f.op not in READ_ONLY_OPS:
            v = f.val & 0xFFFFFF
            if LOW_END <= v < BLOCK_LO:
                written.update(range(v, v + 2))
    written = {a for a in written if not (SCREENS[0] <= a < SCREENS[1])}
    written.update(range(*SECTOR_BUFFER))
    written = {a for a in written if not (SOUND[0] <= a < SOUND[1])}
    written -= code["game"]          # un dato suelto entre instrucciones: el byte siguiente ya es código
    pc_ranges = load_pc_ranges(args.accesos)
    base_islands = merge_ranges(written, 16)
    targets = {f.val & 0xFFFFFF for f in fields["game"]} | data_ptr_values(imgs["game"], acc_game, 0, code["game"])
    ends = {f.val & 0xFFFFFF for f in fields["game"] if f.op in ("cmpi", "cmpa", "cmp")}
    base_islands, ext = extend_islands(base_islands, targets, acc_game, 0, code["game"], LOW_END, BLOCK_LO, ends)
    for lo, hi, nlo, nhi in ext:
        print("isla del residente $%06X-$%06X ampliada a $%06X-$%06X" % (lo, hi, nlo, nhi))
    game_islands, grew = close_islands(base_islands, pc_ranges.get(-1, ()), LOW_END, BLOCK_LO)
    game_islands = [r for r in game_islands if not (r[0] >= SOUND[0] and r[1] <= SOUND[1])]
    for pc, lo, hi in grew:
        print("isla del residente ampliada por $%06X: $%06X-$%06X" % (pc, lo, hi))
    game_islands = sorted(game_islands + [SOUND])
    # una isla no debe tocar código ejecutable
    for lo, hi in game_islands:
        clash = [a for a in range(lo, hi) if a in code["game"]]
        if clash:
            print("aviso: la isla $%06X-$%06X pisa código en $%06X" % (lo, hi, clash[0]))

    # Islas de cada módulo.
    mod_islands = {}
    mod_end = {}
    for n in names[1:]:
        img = imgs[n]
        mod_end[n] = img.end
        acc = acc_mods.get(MODULE_SECTOR[n], bytearray(MOD_END - MOD_BASE))
        w = set(MOD_BASE + i for i, v in enumerate(acc) if v & A_W and MOD_BASE + i < img.end)
        for f in fields[n]:
            if f.cls == "abs" and f.is_dst and f.op not in READ_ONLY_OPS:
                v = f.val & 0xFFFFFF
                if img.base <= v < img.end:
                    w.update(range(v, v + 2))
        hdr = set(range(MOD_BASE, MOD_BASE + HDR_LEN)) if n != SHOP else set()
        w -= hdr
        for (mn, pc), hoff in TERMINATOR_PATCHES.items():
            if mn == n:
                table = int.from_bytes(img.data[hoff:hoff + 4], "big") & 0xFFFFFF
                w -= {table, table + 1}
        w = {a for a in w if a < MAP_END_AMIGA - MAP_SIZE}       # mapa de trabajo: va al bloque del mapa
        if n != SHOP:
            src = int.from_bytes(img.data[4:8], "big") & 0xFFFFFF
            w = {a for a in w if not (src <= a < src + MAP_SIZE)}   # mapa fuente: solo lo pisa el cambio de turno
        # el mapa del nivel dentro del módulo solo se escribe en la partida de 2 jugadores al cambiar de turno, y es
        # el mapa de trabajo el que se intercambia: las escrituras dentro del mapa fuente son de esa copia
        w -= code[n]
        whole = MODULE_WHOLE_ISLANDS.get(n, [])
        w = {a for a in w if not any(lo <= a < hi for lo, hi in whole)}
        isl = merge_ranges(w, 16)
        isl = [(lo, hi) for lo, hi in isl]
        targets = {f.val & 0xFFFFFF for f in fields[n]} | data_ptr_values(img, acc, MOD_BASE, code[n])
        ends = {f.val & 0xFFFFFF for f in fields[n] if f.op in ("cmpi", "cmpa", "cmp")}
        isl, ext = extend_islands(isl, targets, acc, MOD_BASE, code[n],
                                  MOD_BASE + (HDR_LEN if n != SHOP else 0), min(img.end, MAP_END_AMIGA - MAP_SIZE),
                                  ends)
        for lo, hi, nlo, nhi in ext:
            print("isla de %s $%06X-$%06X ampliada a $%06X-$%06X" % (n, lo, hi, nlo, nhi))
        src_lo = int.from_bytes(img.data[4:8], "big") & 0xFFFFFF if n != SHOP else 0
        isl, grew = close_islands(isl, pc_ranges.get(MODULE_SECTOR[n], ()), MOD_BASE + (HDR_LEN if n != SHOP else 0),
                                  min(img.end, MAP_END_AMIGA - MAP_SIZE))
        for pc, lo, hi in grew:
            print("isla de %s ampliada por $%06X: $%06X-$%06X" % (n, pc, lo, hi))
        isl = [r for r in isl if not any(r[0] >= lo and r[1] <= hi for lo, hi in whole)]
        for lo, hi in whole:
            if any(r[0] < hi and r[1] > lo for r in isl):
                raise SystemExit("%s: una isla se cruza con la zona entera $%06X-$%06X" % (n, lo, hi))
        mod_islands[n] = sorted(isl + whole)

    rom_base = {}
    cur = ROM_MOD_START
    for n in names[1:]:
        rom_base[n] = cur
        cur = (cur + len(imgs[n].data) + ROM_ALIGN - 1) & ~(ROM_ALIGN - 1)
    templates_at = cur
    layout = Layout(game_islands, mod_islands, rom_base, mod_end, frozenset(trusted["game"]),
                    {n: frozenset(trusted[n]) for n in names[1:]}, hw=args.consola)

    rom = bytearray(templates_at + 0x2000)
    lines = ["# mapa para banco.exe --modo md, generado por md/gen/reubicar.py"]
    report = []
    # Residente
    ptr_report = []

    def filter_ptrs(name, locs, pcs, img):
        groups = collections.defaultdict(list)
        keep = set()
        for loc in sorted(locs):
            pc = pcs.get(loc - (0 if name == "game" else MOD_BASE), 0)
            if (name, pc) in NOT_POINTER_PCS or ("*", pc) in NOT_POINTER_PCS:
                continue
            o = loc - img.base
            v = int.from_bytes(img.data[o:o + 4], "big")
            if layout.map_value(v & 0xFFFFFF, name) is None:
                continue
            groups[pc].append((loc, v))
            keep.add(loc)
        for pc in sorted(groups):
            g = groups[pc]
            ptr_report.append("%s lector $%06X: %d punteros, p. ej. %s" % (
                name, pc, len(g), " ".join("$%06X=%08X" % x for x in g[:4])))
        return keep

    ptr_game = set(a for a in range(0x400, 0x40000) if acc_game[a] & A_PTR and a not in code["game"])
    ptr_game = filter_ptrs("game", ptr_game, pc_game, imgs["game"])
    data, st = relocate_image("game", imgs["game"], fields["game"], layout, ptr_game, 0x400)
    rom[0x400:0x400 + len(data)] = data
    report.append("game: " + ", ".join("%s %d" % kv for kv in sorted(st.items())))
    # Módulos
    for n in names[1:]:
        acc = acc_mods.get(MODULE_SECTOR[n], bytearray(MOD_END - MOD_BASE))
        ptrs = set(MOD_BASE + i for i, v in enumerate(acc) if v & A_PTR and MOD_BASE + i not in code[n]
                   and MOD_BASE + i < imgs[n].end)
        ptrs = filter_ptrs(n, ptrs, pc_mods.get(MODULE_SECTOR[n], {}), imgs[n])
        if n != SHOP:
            for off in range(0, HDR_LEN, 4):
                if off not in HEADER_ENTRIES:
                    ptrs.add(MOD_BASE + off)
        data, st = relocate_image(n, imgs[n], fields[n], layout, ptrs, rom_base[n])
        for (mn, pc), hoff in TERMINATOR_PATCHES.items():
            if mn != n:
                continue
            o = pc - MOD_BASE
            assert data[o:o + 4] == bytes([0x33, 0xFC, 0xFF, 0xFF]), "%s $%06X no es move.w #$FFFF,abs.l" % (n, pc)
            table = int.from_bytes(imgs[n].data[hoff:hoff + 4], "big") & 0xFFFFFF
            t = table
            while int.from_bytes(imgs[n].data[t - MOD_BASE:t - MOD_BASE + 2], "big") < 0x8000:
                t += EVENT_STRIDE
            rt, rtable = rom_base[n] + t - MOD_BASE, rom_base[n] + table - MOD_BASE
            assert rt >> 16 == rtable >> 16, "el cierre de la tabla cae en otra página de 64 KB"
            data[o:o + 8] = bytes([0x31, 0xFC]) + (rt & 0xFFFF).to_bytes(2, "big") + \
                ((layout.hdr_dst + hoff + 2) & 0xFFFF).to_bytes(2, "big") + bytes([0x4E, 0x71])
            st["cierre de tabla"] += 1
        rom[rom_base[n]:rom_base[n] + len(data)] = data
        report.append("%s: en ROM $%06X-$%06X; %s" % (n, rom_base[n], rom_base[n] + len(data),
                                                     ", ".join("%s %d" % kv for kv in sorted(st.items()))))
    # Plantillas por módulo: cabecera (reubicada, tal como queda en la copia de ROM) y trampolines.
    t = templates_at
    tmpl = {}
    for n in names[1:]:
        hdr = bytes(rom[rom_base[n]:rom_base[n] + HDR_LEN])
        th = bytearray()
        for slot in layout.thunk_slots:
            th += bytes([0x4E, 0xF9]) + (rom_base[n] + slot).to_bytes(4, "big")
        rom[t:t + HDR_LEN] = hdr
        rom[t + HDR_LEN:t + HDR_LEN + len(th)] = th
        tmpl[n] = (t, t + HDR_LEN, len(th))
        t += HDR_LEN + len(th)
        t = (t + 1) & ~1
    rom_end = (t + ROM_ALIGN - 1) & ~(ROM_ALIGN - 1)
    rom = rom[:rom_end]

    # Mapa del banco
    lines.append("inicio 400 %X" % (BLOCK_DST + (BLOCK_HI - BLOCK_LO)))
    lines.append("leer 400 40000")
    lines.append("leer %X %X" % (ROM_MOD_START, rom_end))
    # lo que en la imagen era RAM no se puede leer de la ROM
    lines.append("veneno %X 40000" % BLOCK_LO)
    for lo, hi in game_islands:
        if lo < 0x40000 and (lo, hi) != SOUND:      # en la isla del sonido también hay código
            lines.append("veneno %X %X" % (lo, min(hi, 0x40000)))
    def data_parts(n, lo, hi):
        """Trozos de [lo, hi) sin código (en una zona entera el código se ejecuta en la ROM)."""
        out, a = [], lo
        while a < hi:
            if a in code[n]:
                a += 1
                continue
            b = a
            while b < hi and b not in code[n]:
                b += 1
            out.append((a, b))
            a = b
        return out

    for n in names[1:]:
        for lo, hi in mod_islands[n]:
            for a, b in data_parts(n, lo, hi):
                lines.append("veneno %X %X" % (rom_base[n] + a - MOD_BASE, rom_base[n] + b - MOD_BASE))
    lines.append("pantalla %X %X" % SCREENS)     # solo en el banco: en la consola no hay pantallas en memoria
    lines.append("escribir %X %X" % (BLOCK_DST, BLOCK_DST + (BLOCK_HI - BLOCK_LO)))
    lines.append("escribir %X %X" % (SHADOW, layout.free_lo))
    lines.append("escribir %X %X" % (layout.map_dst, 0x1000000))
    # valores iniciales: ventana baja e islas desde la imagen reubicada; el bloque alto desde la imagen hasta $40000
    lines.append("init 400 %X %X" % (SHADOW + 0x400, LOW_END - 0x400))
    for (lo, hi), d in layout.game_islands.items():
        if hi <= 0x40000:
            lines.append("init %X %X %X" % (lo, d, hi - lo))
    lines.append("init %X %X %X" % (BLOCK_LO, BLOCK_DST, 0x40000 - BLOCK_LO))
    # traducción para guiones y volcados
    for lo, hi, d in layout.ram_ranges():
        lines.append("tramo %X %X %X" % (lo, hi, d))
    lines.append("tramo %X %X %X" % (MAP_END_AMIGA - MAP_SIZE, MAP_END_AMIGA, layout.map_dst))
    lines.append("tramo %X %X %X" % (MOD_BASE, MOD_BASE + HDR_LEN, layout.hdr_dst))
    for i, slot in enumerate(layout.thunk_slots):
        lines.append("trampolin %X %d" % (layout.thunk_dst + 6 * i, JMP_CYCLES))
    # Instrucciones del residente que leen código como dato (fallos del original: tablas que se salen). En el banco
    # leen la memoria del Amiga original; en la consola hay que reescribirlas (ver el informe).
    code_reads = load_code_reads(args.accesos)
    map_readers = {pc for m, rs in pc_ranges.items() for pc, k, lo, hi in rs
                   if k == "R" and lo < MAP_END_AMIGA and hi >= MAP_END_AMIGA - MAP_SIZE}
    sector_mod = {v: k for k, v in MODULE_SECTOR.items()}
    orig_pcs = set()
    for m, pc, lo, hi, k in code_reads:
        if k == "M" and pc not in map_readers:
            continue      # p. ej. el fondo lejano leyendo gráficos pasado $80000: solo dibujo, sin efecto en la lógica
        if pc < 0x40000:
            orig_pcs.add((pc, pc in map_readers))
        elif m in sector_mod:
            n = sector_mod[m]
            orig_pcs.add((rom_base[n] + pc - MOD_BASE, pc in map_readers))
    if args.original:
        for pc, is_map in sorted(orig_pcs):
            lines.append("original %X%s" % (pc, " mapa" if is_map else ""))
    # cargas: sector 0 al búfer; cada módulo: cabecera, trampolines e islas
    lines.append("carga 0 disco")
    for n in names[1:]:
        sec = MODULE_SECTOR[n]
        h, th, thl = tmpl[n]
        lines.append("carga %d bloque %X %X %X" % (sec, h, layout.hdr_dst, HDR_LEN))
        lines.append("carga %d bloque %X %X %X" % (sec, th, layout.thunk_dst, thl))
        for (lo, hi), d in layout.mod_islands[n].items():
            lines.append("carga %d bloque %X %X %X" % (sec, rom_base[n] + lo - MOD_BASE, d, hi - lo))
        # vista del Amiga para volcados: islas en la RAM y el resto del módulo en su copia de la ROM
        for (lo, hi), d in layout.mod_islands[n].items():
            for a, b in data_parts(n, lo, hi):
                lines.append("carga %d vista %X %X %X" % (sec, a, b, d + a - lo))
        lines.append("carga %d vista %X %X %X" % (sec, MOD_BASE, mod_end[n], rom_base[n]))
    # la ROM de las islas de módulo está envenenada: el banco copia con mem[] directo, sin comprobar
    if args.consola:
        lines.append("escribir %X %X" % (layout.hw_dst, layout.free_hi))   # registros del Amiga y RAM del controlador
    (out / "mapa_banco.txt").write_text("\n".join(lines) + "\n", encoding="ascii", newline="\n")
    if args.consola:
        # Lo que necesita el controlador de la consola (md/port): copias iniciales, reglas de carga y direcciones.
        cons = {
            "inicio_pc": 0x400, "inicio_ssp": BLOCK_DST + (BLOCK_HI - BLOCK_LO),
            "sombra": SHADOW, "hw": layout.hw_dst, "marcador": layout.hud_dst, "ram_lo": layout.free_lo, "ram_hi": layout.free_hi,
            "mapa": [layout.map_dst, layout.map_end_dst], "cabecera": layout.hdr_dst, "rom_fin": rom_end,
            "rom_base": rom_base,
            "init": [[0x400, SHADOW + 0x400, LOW_END - 0x400]] +
                    [[lo, d, hi - lo] for (lo, hi), d in layout.game_islands.items() if hi <= 0x40000] +
                    [[BLOCK_LO, BLOCK_DST, 0x40000 - BLOCK_LO]],
            "cargas": {}, "disco": [0],
            "traducir": [[lo, hi, d] for lo, hi, d in layout.ram_ranges()] +
                        [[MAP_END_AMIGA - MAP_SIZE, MAP_END_AMIGA, layout.map_dst], [MOD_BASE, MOD_BASE + HDR_LEN, layout.hdr_dst]],
        }
        for n in names[1:]:
            sec = MODULE_SECTOR[n]
            h, th, thl = tmpl[n]
            c = [[h, layout.hdr_dst, HDR_LEN], [th, layout.thunk_dst, thl]]
            c += [[rom_base[n] + lo - MOD_BASE, d, hi - lo] for (lo, hi), d in layout.mod_islands[n].items()]
            cons["cargas"][str(sec)] = c
        import json
        (out / "consola.json").write_text(json.dumps(cons, indent=1) + "\n", encoding="ascii", newline="\n")
    (out / "rom_banco.bin").write_bytes(rom)

    rep = ["Reubicación para la Mega Drive", ""]
    rep.append("RAM: bloque $%06X-$%06X; ventana baja $%06X-$%06X; mapa $%06X-$%06X; cabecera $%06X; "
               "trampolines $%06X; islas de módulo desde $%06X; libre desde $%06X (%d bytes hasta $1000000)" % (
                   BLOCK_DST, BLOCK_DST + BLOCK_HI - BLOCK_LO, SHADOW, SHADOW + LOW_END, layout.map_dst,
                   layout.map_end_dst, layout.hdr_dst, layout.thunk_dst, layout.mod_ram, layout.free_lo,
                   0x1000000 - layout.free_lo))
    rep.append("islas del residente: " + " ".join("$%06X-$%06X->$%06X" % (lo, hi, d)
                                                    for (lo, hi), d in layout.game_islands.items()))
    for n in names[1:]:
        rep.append("islas de %s: %s" % (n, " ".join("$%06X-$%06X" % r for r in mod_islands[n])))
    rep += ["", "Instrucciones que leen código como dato (pc: rango leído; en la consola hay que tratarlas aparte):"]
    rep += ["  %s $%06X: %s $%06X-$%06X" % ("residente" if pc < 0x40000 else "módulo (sector %d)" % m if m >= 0 else
                                            "módulo", pc, "código" if k == "C" else "espejo", lo, hi)
            for m, pc, lo, hi, k in code_reads]
    rep += [""] + report + [""] + sorted(set(layout.report)) + ["", "Punteros en datos por instrucción lectora:"] + ptr_report + \
        ["", "Punteros añadidos al completar las tablas:"] + table_report
    (out / "informe_reubicacion.txt").write_text("\n".join(rep) + "\n", encoding="utf-8", newline="\n")
    print("\n".join(rep[:6 + len(names)]))
    print("avisos: %d (ver %s)" % (len(set(layout.report)), out / "informe_reubicacion.txt"))
    print("ROM del banco: %s (%d bytes)" % (out / "rom_banco.bin", len(rom)))


if __name__ == "__main__":
    main()
