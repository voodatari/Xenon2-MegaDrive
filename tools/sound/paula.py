#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Modelo de referencia de Paula (los 4 canales de audio del Amiga) para comparar el controlador de sonido de la
Mega Drive: toma las escrituras a los registros de audio que registra el banco (bench.exe --modo amiga --paula F) y
las muestras de la memoria del juego, y escribe un WAV.

Lo que el motor de sonido del juego necesita (Enhanced Recomp, docs/re-notes/audio-notes.md):
- LC y LEN se toman al arrancar el DMA del canal y al acabar cada vuelta del búfer;
- el periodo se lee en cada muestra (una muestra cada PER ciclos de 3,546895 MHz en PAL);
- volumen 0-64 (bits 0-6 de AUDxVOL, 64 o más = 64); sin modulación entre canales;
- al quitar el DMA el canal calla.
Canales 0 y 3 a la izquierda, 1 y 2 a la derecha; --mono los suma (la Mega Drive saca el DAC en mono).

Uso: paula.py REGISTRO MEMORIA SALIDA.wav [--hz 48000] [--mono] [--filtro] [--desde IMAGEN] [--hasta IMAGEN]
             [--disco disc2.bin]
  MEMORIA: game_0400.bin (la imagen del juego desde $400) de los datos del jugador. Con --disco, lo que hay desde
  $54E00 es el módulo de la tienda y el final (sector 1476), que trae sus propias muestras.
"""
import argparse
import math
import struct
import wave

RELOJ = 3546895.0          # ciclos de color por segundo (PAL)
IMAGEN_HZ = RELOJ / (227 * 313)   # 49,92 imágenes por segundo
LINEAS = 313


class Canal:
    def __init__(self):
        self.lc = self.len = self.per = self.vol = 0
        self.dma = False
        self.ptr = 0
        self.resta = 0          # palabras que quedan de la vuelta
        self.byte = 0           # 0 o 1 dentro de la palabra
        self.fase = 0.0         # ciclos acumulados hacia la siguiente muestra
        self.muestra = 0

    def arrancar(self):
        self.ptr = self.lc & 0x7FFFE
        self.resta = self.len or 0x10000
        self.byte = 0
        self.fase = 0.0


def leer_registro(path):
    ev = []
    for linea in open(path, encoding="ascii"):
        p = linea.split()
        if len(p) == 4:
            ev.append((int(p[0]) + int(p[1]) / LINEAS, int(p[2], 16), int(p[3], 16)))
    return ev


def generar(ev, mem, hz, desde, hasta, modulo=b""):
    """Lista de (izquierda, derecha) por muestra de salida, -1..1 (sin filtro)."""
    ch = [Canal() for _ in range(4)]
    def s8(a):
        a &= 0x7FFFF
        m, i = (modulo, a - 0x54E00) if a >= 0x54E00 else (mem, a - 0x400)
        v = m[i] if 0 <= i < len(m) else 0
        return v - 256 if v >= 128 else v
    out = []
    t0 = desde / IMAGEN_HZ
    n = int((hasta - desde) / IMAGEN_HZ * hz)
    paso = RELOJ / hz                       # ciclos de color por muestra de salida
    k = 0
    for i in range(n):
        t = t0 + i / hz
        tim = t * IMAGEN_HZ                 # en imágenes
        while k < len(ev) and ev[k][0] <= tim:
            _, reg, v = ev[k]
            k += 1
            if reg == 0x096:
                for c in range(4):
                    if v & (1 << c):
                        on = bool(v & 0x8000)
                        if on and not ch[c].dma:
                            ch[c].dma = True
                            ch[c].arrancar()
                        elif not on:
                            ch[c].dma = False
            elif 0x0A0 <= reg < 0x0E0:
                c, r = (reg - 0x0A0) >> 4, reg & 0xF
                if r == 0x0:
                    ch[c].lc = (ch[c].lc & 0xFFFF) | (v << 16)
                elif r == 0x2:
                    ch[c].lc = (ch[c].lc & 0xFFFF0000) | v
                elif r == 0x4:
                    ch[c].len = v
                elif r == 0x6:
                    ch[c].per = v
                elif r == 0x8:
                    ch[c].vol = min(v & 0x7F, 64)
        lr = [0.0, 0.0]
        for c, x in enumerate(ch):
            if not x.dma or x.per < 1:
                continue
            per = max(x.per, 124)
            x.fase += paso
            while x.fase >= per:
                x.fase -= per
                x.muestra = s8(x.ptr + x.byte)
                x.byte ^= 1
                if x.byte == 0:
                    x.ptr += 2
                    x.resta -= 1
                    if x.resta <= 0:
                        x.arrancar()
            lr[0 if c in (0, 3) else 1] += x.muestra * x.vol / (128.0 * 64 * 2)
        out.append(lr)
    return out


def filtro_a500(muestras, hz, fc=4900.0):
    """El filtro RC fijo del A500 (un polo, ~4,9 kHz)."""
    a = 1 - math.exp(-2 * math.pi * fc / hz)
    y = [0.0, 0.0]
    res = []
    for l, r in muestras:
        y[0] += a * (l - y[0])
        y[1] += a * (r - y[1])
        res.append((y[0], y[1]))
    return res


def escribir_wav(path, muestras, hz, mono):
    with wave.open(path, "wb") as w:
        w.setnchannels(1 if mono else 2)
        w.setsampwidth(2)
        w.setframerate(hz)
        b = bytearray()
        for l, r in muestras:
            for v in ([(l + r) / 2] if mono else [l, r]):
                b += struct.pack("<h", max(-32768, min(32767, int(round(v * 32767)))))
        w.writeframes(bytes(b))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("registro")
    ap.add_argument("memoria")
    ap.add_argument("salida")
    ap.add_argument("--hz", type=int, default=48000)
    ap.add_argument("--mono", action="store_true")
    ap.add_argument("--filtro", action="store_true")
    ap.add_argument("--desde", type=float, default=0)
    ap.add_argument("--hasta", type=float, default=None)
    ap.add_argument("--disco")
    a = ap.parse_args()
    ev = leer_registro(a.registro)
    mem = open(a.memoria, "rb").read()
    hasta = a.hasta if a.hasta is not None else ev[-1][0] + 1
    modulo = open(a.disco, "rb").read()[1476 * 512:1476 * 512 + 0x80000 - 0x54E00] if a.disco else b""
    m = generar(ev, mem, a.hz, a.desde, hasta, modulo)
    if a.filtro:
        m = filtro_a500(m, a.hz)
    escribir_wav(a.salida, m, a.hz, a.mono)
    print("%s: %.1f s, %d muestras a %d Hz" % (a.salida, len(m) / a.hz, len(m), a.hz))


if __name__ == "__main__":
    main()
