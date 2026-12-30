#!/usr/bin/env python3
"""Fase 0: memoria que el juego escribe de verdad, a partir de los mapas de escrituras de la CPU.

Cada mapa (512 KB, uno por partida grabada) lo genera una copia de pruebas del port de PC con X2_WRITEMAP: el byte de
cada dirección tiene el bit n puesto si la CPU la escribió con $E04 == n (nivel; 0 = antes de la primera partida) y el
bit 7 si la escribió durante una carga de disco (vector de vblank = $2098), que en la Mega Drive no existe.

uso: python -I measurements/f0_ram.py MAPA.bin [MAPA.bin ...]
"""
import sys

ZONES = [
    (0x000000, 0x000400, "vectores"),
    (0x000400, 0x009658, "código+variables residentes"),
    (0x009658, 0x019F9E, "datos residentes"),
    (0x019F9E, 0x01BB80, "motor de sonido"),
    (0x01BB80, 0x01C400, "cabeceras de muestras"),
    (0x01C400, 0x03FC00, "gráficos"),
    (0x03FC00, 0x044000, "tablas/pila"),
    (0x044000, 0x054E00, "pantallas/búfer de pista"),
    (0x054E00, 0x080000, "módulo de nivel"),
]


def runs(addrs, gap=16):
    out = []
    for a in addrs:
        if out and a - out[-1][1] <= gap:
            out[-1][1] = a
        else:
            out.append([a, a])
    return out


def main():
    maps = [open(p, "rb").read() for p in sys.argv[1:]]
    m = bytearray(0x80000)
    for mp in maps:
        for i, b in enumerate(mp):
            if b:
                m[i] |= b
    game = [i for i in range(0x80000) if m[i] & 0x7F]
    load_only = [i for i in range(0x80000) if m[i] == 0x80]
    print("partidas: %d" % len(maps))
    print("bytes escritos fuera de las cargas: %d (%.1f KB); solo durante cargas: %d" % (
        len(game), len(game) / 1024, len(load_only)))
    print()
    print("%-28s %10s %10s" % ("zona", "escritos", "en carga"))
    for lo, hi, name in ZONES:
        g = sum(1 for i in range(lo, hi) if m[i] & 0x7F)
        lo_ = sum(1 for i in range(lo, hi) if m[i] == 0x80)
        print("%-28s %10d %10d" % (name, g, lo_))
    print()
    print("por nivel (bytes escritos con $E04 = n, fuera de cargas y sin pantallas):")
    for lv in range(7):
        n = sum(1 for i in range(0x80000) if m[i] & (1 << lv) and not (0x44000 <= i < 0x54E00))
        print("  nivel %d: %6d bytes (%.1f KB)" % (lv, n, n / 1024))
    print()
    for lo, hi, name in ZONES:
        if name.startswith("pantallas"):
            continue
        rr = runs([i for i in range(lo, hi) if m[i] & 0x7F])
        if not rr:
            continue
        big = sorted(rr, key=lambda r: r[0] - r[1])[:12]
        print("%s: %d tramos; mayores: %s" % (name, len(rr), ", ".join(
            "$%X-$%X (%d)" % (a, b, b - a + 1) for a, b in sorted(big))))


if __name__ == "__main__":
    main()
