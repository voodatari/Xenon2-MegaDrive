#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compara dos WAV de la misma música: la referencia de Paula (paula.py, 48 kHz) y la salida de la consola (a la
frecuencia del Z80, mono). Las dos se pasan a mono, se dejan por debajo de CORTE Hz con un filtro de ventana, se lleva
la referencia a la frecuencia de la otra, se busca el desfase y la ganancia que mejor encajan y se da, por tramos, la
relación entre la señal y el error (dB). Sin numpy (Python puro): conviene comparar unos segundos cada vez.

Uso: compare_audio.py REF.wav CONSOLA.wav [--desde S] [--dur S] [--corte 4000] [--tramo 1] [--desfase-max 0.2]
"""
import argparse
import math
import struct
import wave


def leer(path):
    with wave.open(path, "rb") as w:
        hz, nc, sw, n = w.getframerate(), w.getnchannels(), w.getsampwidth(), w.getnframes()
        raw = w.readframes(n)
    if sw == 1:                                            # 8 bits sin signo (bench.exe --sonido)
        v = [256 * (b - 128) for b in raw]
    else:
        assert sw == 2
        v = struct.unpack("<%dh" % (n * nc), raw)
    if nc == 2:
        return [(v[2 * i] + v[2 * i + 1]) / 2.0 for i in range(n)], hz
    return [float(x) for x in v], hz


def paso_bajo(x, hz, corte, taps=63):
    h = []
    m = taps // 2
    for i in range(taps):
        k = i - m
        s = 2 * corte / hz if k == 0 else math.sin(2 * math.pi * corte / hz * k) / (math.pi * k)
        h.append(s * (0.54 - 0.46 * math.cos(2 * math.pi * i / (taps - 1))))
    g = sum(h)
    h = [c / g for c in h]
    n = len(x)
    y = [0.0] * n
    for i in range(n):
        a = 0.0
        lo = max(0, i - m)
        hi = min(n, i + m + 1)
        for j in range(lo, hi):
            a += x[j] * h[j - i + m]
        y[i] = a
    return y


def remuestrear(x, hz, hz2, n2, t0):
    """n2 valores de x en los instantes t0 + i/hz2 (interpolación lineal)."""
    y = []
    for i in range(n2):
        t = (t0 + i / hz2) * hz
        j = int(t)
        f = t - j
        if j + 1 >= len(x) or j < 0:
            y.append(0.0)
        else:
            y.append(x[j] * (1 - f) + x[j + 1] * f)
    return y


def correlacion(a, b, lag):
    s = 0.0
    if lag >= 0:
        for i in range(len(a) - lag):
            s += a[i + lag] * b[i]
    else:
        for i in range(len(b) + lag):
            s += a[i] * b[i - lag]
    return s


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ref")
    ap.add_argument("consola")
    ap.add_argument("--desde", type=float, default=0.0)
    ap.add_argument("--dur", type=float, default=4.0)
    ap.add_argument("--corte", type=float, default=4000.0)
    ap.add_argument("--tramo", type=float, default=1.0)
    ap.add_argument("--desfase-max", type=float, default=0.2)
    a = ap.parse_args()
    r, hr = leer(a.ref)
    c, hc = leer(a.consola)
    margen = a.desfase_max + 0.05
    i0, i1 = int(max(0, a.desde - margen) * hr), int((a.desde + a.dur + margen) * hr)
    rf = paso_bajo(r[i0:i1], hr, a.corte)
    t_r0 = i0 / hr
    j0, j1 = int(a.desde * hc), int((a.desde + a.dur) * hc)
    cf = paso_bajo(c[j0:j1], hc, a.corte)
    n = len(cf)
    # desfase: grueso a 1/8 y fino alrededor
    def ref_en(desfase):
        return remuestrear(rf, hr, hc, n, a.desde + desfase - t_r0)
    mejor, dmejor = -1e30, 0.0
    paso = 8 / hc
    d = -a.desfase_max
    cd = cf[::8]
    while d <= a.desfase_max:
        rr = ref_en(d)[::8]
        s = correlacion(rr, cd, 0)
        if s > mejor:
            mejor, dmejor = s, d
        d += paso
    for k in range(-8, 9):
        dd = dmejor + k / hc
        s = correlacion(ref_en(dd), cf, 0)
        if s > mejor:
            mejor, dbest = s, dd
            dmejor = dbest
    rr = ref_en(dmejor)
    g = sum(x * y for x, y in zip(rr, cf)) / max(1e-9, sum(y * y for y in cf))
    print("desfase %.4f s (la consola va %s), ganancia consola->ref %.3f" %
          (dmejor, "detrás" if dmejor < 0 else "delante", g))
    t = int(a.tramo * hc)
    tot_s = tot_e = 0.0
    for k in range(0, n - t + 1, t):
        s = sum(x * x for x in rr[k:k + t])
        e = sum((x - g * y) ** 2 for x, y in zip(rr[k:k + t], cf[k:k + t]))
        tot_s += s
        tot_e += e
        print("  %6.2f s: RMS ref %6.0f, consola %6.0f, señal/error %5.1f dB" %
              (a.desde + k / hc, math.sqrt(s / t), math.sqrt(sum(y * y for y in cf[k:k + t]) / t),
               10 * math.log10(max(s, 1e-9) / max(e, 1e-9))))
    print("total: señal/error %.1f dB" % (10 * math.log10(max(tot_s, 1e-9) / max(tot_e, 1e-9))))


if __name__ == "__main__":
    main()
