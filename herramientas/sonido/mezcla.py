#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Modelo del sonido de la consola, con la misma aritmética entera que el controlador (md/port/sonido.c): sirve para
elegir la frecuencia y la ganancia y para comparar con paula.py antes de mirarlo en la ROM.

Cómo suena en la Mega Drive:
- el 68000 imita Paula: los cambios de registros que el juego hace en una VBL se aplican al final de esa VBL. Los
  encendidos de DMA se recogen en el momento (enganches en las escrituras a DMACON), con el LC/LEN que había entonces;
  el LC/LEN que queda al final de la VBL es el de la vuelta siguiente;
- cada imagen mezcla los 4 canales en mono: posición 16.16, (muestra * volumen) >> 6 por canal, suma, por la ganancia
  >> 4, recorte a 8 bits;
- el Z80 saca un byte al DAC del YM2612 a cada desbordamiento del temporizador A (FM / 144 / N:
  cuenta una vez por muestra FM).

Uso: mezcla.py REGISTRO DATOS SALIDA.wav [--n 5] [--ntsc] [--ganancia 4] [--desde IMAGEN] [--hasta IMAGEN]
                [--ritmo-amiga]
  DATOS: la carpeta de assets del jugador (game_0400.bin y disc2.bin); el módulo de la tienda se lee del disco.
"""
import argparse
import os
import sys
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paula  # noqa: E402

MD_RELOJ = {"pal": 53203424, "ntsc": 53693175}       # reloj maestro de la consola
LINEAS = {"pal": 313, "ntsc": 262}
SECTOR_TIENDA = 1476                                 # módulo 6 (tienda y final), cargado en $54E00


def frecuencia(n, region):
    """Muestras por segundo del Z80: un desbordamiento del temporizador A cada N muestras FM (144 ciclos)."""
    return MD_RELOJ[region] / 7 / 144 / n


def imagenes_por_segundo(region):
    return MD_RELOJ[region] / (3420 * LINEAS[region])


class Memoria:
    """Lo que el canal lee: la imagen del juego por debajo de $54E00 y el módulo de la tienda por encima."""
    def __init__(self, juego, disco):
        self.juego = juego
        o = SECTOR_TIENDA * 512
        self.modulo = disco[o:o + 0x80000 - 0x54E00]

    def s8(self, a):
        a &= 0x7FFFF
        if a >= 0x54E00:
            i, m = a - 0x54E00, self.modulo
        else:
            i, m = a - 0x400, self.juego
        v = m[i] if 0 <= i < len(m) else 0
        return v - 256 if v >= 128 else v


class Canal:
    def __init__(self):
        self.lc = self.len = self.per = self.vol = 0       # registros (la RAM que el juego escribe)
        self.pend = None                                   # (lc, len) de un encendido de esta VBL
        self.parar = False
        self.act = False
        self.ptr = self.tam = self.idx = self.frac = 0
        self.paso = 0
        self.v = 0


def mezclar(ev, mem, n, region, ganancia, desde, hasta, ips=None, exacto=False):
    """exacto: cada escritura en su instante (solo para separar el efecto de agrupar por VBL del de la mezcla)."""
    fs = frecuencia(n, region)
    ips = ips or imagenes_por_segundo(region)
    K = int(paula.RELOJ * 65536 / fs)                      # paso 16.16 = K / periodo
    ch = [Canal() for _ in range(4)]
    dma = [0]

    def escribir(reg, v):
        if reg == 0x096:
            for c in range(4):
                if v & (1 << c):
                    if v & 0x8000:
                        if not dma[0] >> c & 1:
                            ch[c].pend = (ch[c].lc, ch[c].len)
                            ch[c].parar = False
                        dma[0] |= 1 << c
                    else:
                        dma[0] &= ~(1 << c)
                        ch[c].pend = None
                        ch[c].parar = True
        elif 0x0A0 <= reg < 0x0E0:
            x, r = ch[(reg - 0x0A0) >> 4], reg & 0xF
            if r == 0x0:
                x.lc = (x.lc & 0xFFFF) | (v << 16)
            elif r == 0x2:
                x.lc = (x.lc & 0xFFFF0000) | v
            elif r == 0x4:
                x.len = v
            elif r == 0x6:
                x.per = v
            elif r == 0x8:
                x.vol = v

    def confirmar():                                       # lo que hace el controlador al final de la VBL
        for x in ch:
            if x.pend is not None:
                lc, ln = x.pend
                x.ptr, x.tam, x.idx, x.frac, x.act = lc & 0x7FFFE, 2 * (ln or 0x10000), 0, 0, True
                if exacto:          # como paula.py: el primer byte suena un periodo después de encender
                    x.pre = True
            elif x.parar:
                x.act = False
            x.pend, x.parar = None, False
            x.paso = K // max(x.per, 124) if x.per else 0
            x.v = min(x.vol & 0x7F, 64)
            if getattr(x, "pre", False):    # posición -1 + un paso (paula.py avanza antes de leer)
                p = -65536 + x.paso
                x.idx, x.frac, x.pre = p >> 16, p & 0xFFFF, False

    out = []
    picos = 0
    k = 0
    while k < len(ev) and ev[k][0] < desde:
        k += 1
    f = int(desde)
    for i in range(int((hasta - desde) / ips * fs)):
        t = desde + i * ips / fs                           # en imágenes
        if exacto:
            while k < len(ev) and ev[k][0] <= t:
                escribir(ev[k][1], ev[k][2])
                k += 1
                confirmar()
        else:
            while f <= t:                                  # VBL de la imagen f: sus escrituras y el final
                while k < len(ev) and ev[k][0] < f + 1:
                    escribir(ev[k][1], ev[k][2])
                    k += 1
                confirmar()
                f += 1
        s = 0
        for x in ch:
            if not x.act or not x.paso:
                continue
            if x.idx >= 0:
                s += (mem.s8(x.ptr + x.idx) * x.v) >> 6
            fr = x.frac + (x.paso & 0xFFFF)
            x.idx += (x.paso >> 16) + (fr >> 16)
            x.frac = fr & 0xFFFF
            while x.idx >= x.tam:                          # fin de la vuelta: LC/LEN de los registros
                x.idx -= x.tam
                x.ptr, x.tam = x.lc & 0x7FFFE, 2 * (x.len or 0x10000)
        y = (s * ganancia) >> 4
        if y > 127 or y < -128:
            picos += 1
            y = max(-128, min(127, y))
        out.append(y)
    return out, fs, picos


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("registro")
    ap.add_argument("datos")
    ap.add_argument("salida")
    ap.add_argument("--n", type=int, default=5)
    ap.add_argument("--ntsc", action="store_true")
    ap.add_argument("--ganancia", type=int, default=4)
    ap.add_argument("--desde", type=float, default=0)
    ap.add_argument("--hasta", type=float, default=None)
    ap.add_argument("--ritmo-amiga", action="store_true", help="VBL a 49,92 Hz como el Amiga (para comparar)")
    ap.add_argument("--exacto", action="store_true", help="cada escritura en su instante, no al final de la VBL")
    a = ap.parse_args()
    ev = paula.leer_registro(a.registro)
    mem = Memoria(open(a.datos + "/game_0400.bin", "rb").read(), open(a.datos + "/disc2.bin", "rb").read())
    hasta = a.hasta if a.hasta is not None else ev[-1][0] + 1
    out, fs, picos = mezclar(ev, mem, a.n, "ntsc" if a.ntsc else "pal", a.ganancia, a.desde, hasta,
                             paula.IMAGEN_HZ if a.ritmo_amiga else None, a.exacto)
    with wave.open(a.salida, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(int(round(fs)))
        w.writeframes(b"".join((v * 256).to_bytes(2, "little", signed=True) for v in out))
    print("%s: %.1f s a %.1f Hz, %d muestras recortadas de %d" % (a.salida, len(out) / fs, fs, picos, len(out)))


if __name__ == "__main__":
    main()
