# SPDX-License-Identifier: GPL-3.0-or-later
"""Efectos de sonido con el FM del YM2612 y el ruido del PSG, imitando los de Paula (md/port/efectos.c).

El juego tiene 41 efectos (conocimiento/re-notes/audio-notes.md §3): 23 "sintéticos" ($00-$16: un trozo de muestra
en bucle, casi siempre ruido, con barridos de periodo y envolvente de volumen por imagen) y 18 muestras ($80-$91,
explosiones y disparos grabados). Aquí, con la copia del juego del jugador:
- se imita el controlador de efectos ($1B540, una vez por VBL) para saber periodo, volumen y forma de onda de cada
  imagen de los sintéticos;
- se mide cada muestra por tramos de 1/50 s: volumen (valor eficaz), brillo (cruces por cero) y tono (si lo tiene);
- y se deja para la consola un guion por efecto: por cada VBL del juego, frecuencia y nivel del canal FM y periodo y
  nivel del ruido del PSG.
Los timbres (instrumentos FM) son propios: tono puro, cuadrada, onda rica y ruido FM (realimentación máxima).

uso suelto (pruebas): python -I efectos.py game_0400.bin --wav CARPETA  (el original de cada efecto, a 22050 Hz)
"""
import math
import struct
import sys
import wave
from pathlib import Path

RELOJ_PAULA = 3546895            # PAL
RELOJ_PSG = 3579545              # NTSC
RELOJ_FM = 7670453 / 144         # frecuencia de muestreo del FM en NTSC
BASE = 0x400                     # game_0400.bin empieza en $400

TABLA_SINT = 0x1B792             # 24 bytes por efecto
LISTAS_VOL = 0x19F9E + 0x1A20    # desplazamientos (palabras, desde $19F9E) de las listas de volumen
BANCO_INSTR = 0x1BB80            # 20 muestras de la música (largo.l, tasa.w, datos); detrás, +64, las ondas
BANCO_EFECTOS = 0x1BB80 + 0xFF1C # 18 muestras de efectos, igual
TABLA_MUESTRAS = 0x1B352         # 16 bytes por efecto $80-$91 (+13: sin límite de tiempo, +14: barrido)
N_SINT = 0x17
N_MUESTRAS = 18

# Instrumentos FM: (algoritmo, realimentación, ranura portadora, [(MUL, TL) de las ranuras 1-4]). Todas con ataque
# instantáneo, sin caída y caída rápida al soltar: el nivel lo lleva el TL de la portadora en cada imagen. El TL de
# los moduladores, el que mejor da (en amplitud) los armónicos de las ondas del juego con un operador del YM2612 (el
# modulador a TL 0 mueve la fase de la portadora ±4 vueltas): la cuadrada de 4 muestras ($280) y la de 32 ($0), la
# onda rica de 64 ($200); la de $80 es casi un seno.
SENO, CUADRADA, RICA, RUIDO = range(4)
INSTRUMENTOS = [
    (7, 0, 4, [(1, 127), (1, 127), (1, 127), (1, 0)]),      # tono puro
    (4, 0, 4, [(1, 127), (1, 127), (2, 34), (1, 0)]),       # 3 -> 4 a 2:1: armónicos impares (cuadrada)
    (4, 0, 4, [(1, 127), (1, 127), (2, 9), (1, 0)]),         # 3 -> 4 a 1:1, índice alto: todos los armónicos
    (7, 7, 1, [(1, 0), (1, 127), (1, 127), (1, 127)]),      # 1 con realimentación 7: ruido
]
# orden de los registros por ranura en el YM2612: +0 ranura 1, +4 ranura 3, +8 ranura 2, +C ranura 4
DESPL_RANURA = {1: 0, 2: 8, 3: 4, 4: 12}


def instrumento_bytes(i):
    """32 bytes: $30 $34 $38 $3C, $40..., ..., $90...$9C (7 grupos de 4, en el orden de los registros), $B0, $B4, el
    registro del TL de la portadora (sin el canal) y uno de relleno."""
    alg, fb, portadora, ops = INSTRUMENTOS[i]
    por_reg = {}
    for ran, (mul, tl) in enumerate(ops, 1):
        d = DESPL_RANURA[ran]
        por_reg[0x30 + d] = mul & 15            # DT 0
        por_reg[0x40 + d] = tl
        por_reg[0x50 + d] = 31                  # KS 0, AR 31
        por_reg[0x60 + d] = 0                   # AM 0, D1R 0
        por_reg[0x70 + d] = 0                   # D2R 0
        por_reg[0x80 + d] = 0x0F                # D1L 0, RR 15
        por_reg[0x90 + d] = 0                   # SSG-EG apagado
    return bytes(por_reg[r] for r in range(0x30, 0xA0, 4)) + bytes([fb << 3 | alg, 0xC0, 0x40 + DESPL_RANURA[portadora], 0])


class Imagen:
    def __init__(self, datos):
        self.d = datos

    def b(self, a):
        return self.d[a - BASE]

    def w(self, a):
        return int.from_bytes(self.d[a - BASE:a - BASE + 2], "big")

    def sw(self, a):
        v = self.w(a)
        return v - 0x10000 if v & 0x8000 else v

    def l(self, a):
        return int.from_bytes(self.d[a - BASE:a - BASE + 4], "big")

    def s8(self, a, n):
        return [x - 256 if x > 127 else x for x in self.d[a - BASE:a - BASE + n]]


def base_ondas(m):
    a = BANCO_INSTR
    for _ in range(20):
        a += 6 + m.l(a)
    return a + 64


def ror8(v):
    return ((v >> 1) | ((v & 1) << 7)) & 0xFF, v & 1


def simular_sintetico(m, d, maximo=400):
    """Lo que el controlador ($1B540) escribe en Paula en cada VBL: [(periodo, volumen, desplazamiento de la onda)].
    Devuelve (imágenes, largo de la onda en palabras, inicio del bucle o None si acaba)."""
    r = TABLA_SINT + 24 * d
    per = m.w(r + 8)
    dper, alt = m.sw(r), (m.sw(r + 4), m.sw(r + 6))
    off = (m.w(r + 10), m.w(r + 12))
    rep14, vib15, bits16, bits17 = m.b(r + 14), m.b(r + 15), m.b(r + 16), m.b(r + 17)
    dur, paso_vol = m.b(r + 18), m.b(r + 19)
    largo = m.w(r + 22)
    c24, c25, c27 = rep14, vib15, 1
    ptr = 0x19F9E + m.w(LISTAS_VOL + 2 * m.b(r + 20))
    vol = 0
    salida = []
    for _ in range(maximo):
        if dur:
            dur -= 1
            if dur == 0:
                return salida, largo, None
        if vib15:
            c25 = (c25 - 1) & 0xFF
            if c25 == 0:
                c25 = vib15
                bits16, bit = ror8(bits16)
                per = (per + alt[bit]) & 0xFFFF
        per = (per + dper) & 0xFFFF
        if rep14:
            c24 = (c24 - 1) & 0xFF
            if c24 == 0:
                c24 = rep14
                per = m.w(r + 2)
        c27 = (c27 - 1) & 0xFF
        if c27 == 0:
            c27 = paso_vol
            v = m.b(ptr)
            if v == 0:
                return salida, largo, None
            if v < 0x80:
                ptr += 1
                vol = v
        p = per - 0x10000 if per & 0x8000 else per
        bits17, bit = ror8(bits17)
        salida.append((max(p, 124), vol, off[bit]))
    # sin final: el bucle más corto que repite el final
    for P in range(1, 65):
        if all(salida[i] == salida[i - P] for i in range(maximo // 2, maximo)):
            S = maximo // 2 - P
            while S > 0 and salida[S - 1] == salida[S - 1 + P]:
                S -= 1
            return salida[:S + P], largo, S
    raise SystemExit("efecto %02X: sin final ni bucle" % d)


def muestras(m):
    """[(dirección, bytes, periodo de Paula, imágenes que dura, sin límite)] de los efectos $80-$91."""
    res = []
    a = BANCO_EFECTOS
    for i in range(N_MUESTRAS):
        size, rate = m.l(a), m.w(a + 4)
        per = RELOJ_PSG // rate             # $1B216: 3579545 / tasa
        dur = (size & 0xFFFF) * 50 // rate + 1
        t = TABLA_MUESTRAS + 16 * i
        res.append((a + 6, size, per, dur, m.b(t + 13) != 0))
        a += 6 + size
    return res


# ------------------------------------------------------------------------------------------------- medidas y guion

def medir(x, hz):
    """valor eficaz, cruces por cero por segundo y (tono en Hz, periodicidad 0-1) de un tramo (sin su media)."""
    n = len(x)
    m0 = sum(x) / n
    v = [q - m0 for q in x]
    e = sum(q * q for q in v)
    rms = math.sqrt(e / n)
    zc = sum(1 for k in range(1, n) if (v[k] >= 0) != (v[k - 1] >= 0)) * hz / n / 1
    if e == 0:
        return rms, zc, (0, 0)
    v = v[:min(n, 600)]
    n = len(v)
    e = sum(q * q for q in v) or 1
    def ac(lag):
        return sum(v[i] * v[i + lag] for i in range(n - lag)) / e * n / (n - lag)
    lag = 1
    while lag < n // 2 and ac(lag) > 0:         # fuera del lóbulo principal
        lag += 1
    mejor, ml = 0, 0
    for k in range(lag, min(n // 2, int(hz / 50))):
        c = ac(k)
        if c > mejor:
            mejor, ml = c, k
    return rms, zc, ((hz / ml) if ml else 0, mejor)


def fm_frec(f):
    """bloque y F-number (palabra para $A4/$A0) de una frecuencia en Hz."""
    f = max(16.0, min(f, 6600.0))
    for bloque in range(8):
        fn = round(f * (1 << (21 - bloque)) / RELOJ_FM)
        if fn < 2048:
            return bloque << 11 | max(1, fn)
    return 7 << 11 | 2047


def atenuacion(a, paso):
    """niveles (de `paso` dB) para la amplitud a (1 = a tope)."""
    if a <= 0:
        return 999
    return max(0, round(-20 * math.log10(a) / paso))


# Niveles de los tonos FM y del ruido del PSG. Medidos en GPGX con la ROM de prueba contra el original: así todos los
# efectos quedan igual de fuertes entre sí (±3 dB), y frente a la música como en el port de PC (el MP3 a 0,75 y un canal
# de Paula a tope a media escala; aquí el DAC a tope sale a unos -11 dB): unos 15 dB por debajo del efecto de Paula.
GANANCIA_FM_DB = -4.0
GANANCIA_RUIDO_DB = 6.0
FM_RUIDO_DB = 9.0                # la capa FM de los ruidos, por debajo del ruido del PSG


def imagen_guion(fm_hz, fm_a, ruido_hz, ruido_a):
    """(fm, tl, psg_at, psg_n) de una imagen: frecuencia FM (0 = callado) y amplitud, tasa del ruido y amplitud."""
    tl = 127 if fm_hz <= 0 else max(0, min(127, atenuacion(fm_a, 0.75) - round(GANANCIA_FM_DB / 0.75)))
    fm = fm_frec(fm_hz) if fm_hz > 0 else 0
    if ruido_hz > 0 and ruido_a > 0:
        at = max(0, min(15, atenuacion(ruido_a, 2.0) - round(GANANCIA_RUIDO_DB / 2)))
        n = max(1, min(1023, round(RELOJ_PSG / (32 * ruido_hz))))
    else:
        at, n = 15, 0
    if tl >= 127:
        tl = 127
    return fm, tl, at, n


def onda(m, a, n):
    """De una onda en bucle de n bytes: (ciclos en el bucle, instrumento) por su armónico más fuerte k: con el 3k
    fuerte, cuadrada; con otros, rica (y entonces su tono es el del periodo de la onda, no el del armónico); si no,
    seno."""
    x = [v for v in m.s8(a, n) for _ in range(4)]     # cada muestra 4 veces: Paula la mantiene hasta la siguiente
    N = 4 * n
    def h(k):
        re = sum(x[i] * math.cos(2 * math.pi * k * i / N) for i in range(N))
        im = sum(x[i] * math.sin(2 * math.pi * k * i / N) for i in range(N))
        return math.hypot(re, im)
    hs = {k: h(k) for k in range(1, 3 * n // 2 + 1)}
    k = max(hs, key=hs.get)
    total = math.sqrt(sum(v * v for v in hs.values())) or 1
    tercero = hs.get(3 * k, 0) / hs[k]
    otros = math.sqrt(max(0.0, total ** 2 - hs[k] ** 2 - hs.get(3 * k, 0) ** 2)) / hs[k]
    if otros > 0.4:
        p = next(P for P in range(1, n + 1) if n % P == 0 and all(x[4 * i] == x[4 * ((i + P) % n)] for i in range(n)))
        return n // p, RICA
    return k, CUADRADA if tercero > 0.2 else SENO


def guion_sintetico(m, d):
    imgs, largo, bucle = simular_sintetico(m, d)
    base = base_ondas(m)
    filas = []
    tipos = []
    ondas = {}
    for per, vol, off in imgs:
        tasa = RELOJ_PAULA / per
        x = m.s8(base + off, 2 * largo)
        rms = math.sqrt(sum(q * q for q in x) / len(x)) / 127 * vol / 64
        if largo > 64:                           # ruido: el del PSG cruza el cero a la mitad de su tasa; la de
            if off not in ondas:                 # Paula, tantas veces por muestra como cruce la onda
                ondas[off] = sum(1 for k in range(1, len(x)) if (x[k] >= 0) != (x[k - 1] >= 0)) / len(x)
            psg = 2 * ondas[off] * tasa
            filas.append(imagen_guion(psg / 16, rms * 10 ** (-FM_RUIDO_DB / 20), psg, rms))
            tipos.append(RUIDO)
        else:                                    # onda periódica de 64 palabras
            if off not in ondas:
                ondas[off] = onda(m, base + off, 2 * largo)
            ciclos, inst = ondas[off]
            filas.append(imagen_guion(tasa * ciclos / (2 * largo), rms, 0, 0))
            tipos.append(inst)
    inst = max(set(tipos), key=tipos.count) if tipos else SENO
    return inst, filas, bucle


def guion_muestra(m, i, info):
    lc, size, per, dur, sin_limite = info
    hz = RELOJ_PAULA / per
    x = m.s8(lc, size)
    paso = hz / 50
    filas = []
    tonos = 0
    n = dur if not sin_limite else int(size / paso) + 1
    for t in range(n):
        a, b = int(t * paso), int((t + 1) * paso)
        v = x[a:min(b, size)]
        if len(v) < 8:
            break
        rms, zc, (f, c) = medir(v, hz)
        amp = rms / 127
        if c >= 0.7 and f > 30:                  # con tono: FM a ese tono, el ruido que quede por debajo
            filas.append(imagen_guion(f, amp, 2 * zc, amp * (1 - c)))
            tonos += 1
        else:                                    # ruido: el PSG con el brillo medido, el FM de cuerpo
            filas.append(imagen_guion(max(40.0, zc / 4), amp * 10 ** (-FM_RUIDO_DB / 20), 2 * zc, amp))
    inst = RICA if tonos > len(filas) // 2 else RUIDO
    return inst, filas, None


def guiones(m):
    """{orden: (instrumento, filas, bucle)} de los 41 efectos (orden $00-$16 y $80-$91)."""
    res = {}
    for d in range(N_SINT):
        res[d] = guion_sintetico(m, d)
    for i, info in enumerate(muestras(m)):
        res[0x80 + i] = guion_muestra(m, i, info)
    return res


def generar(juego):
    """Tablas para tablas.s: efectos_instrumentos (30 bytes cada uno) y efectos_guiones (por orden: puntero al guion,
    o 0). Guion: palabra con el número de imágenes, palabra con la imagen del bucle ($FFFF: ninguno), palabra con el
    instrumento; luego 6 bytes por imagen: FM ($A4/$A0, 0 = callado), TL, atenuación del ruido, periodo del ruido."""
    m = Imagen(juego)
    g = guiones(m)
    t = ["    .section .rodata", "    .even", "    .globl efectos_instrumentos, efectos_guiones", "efectos_instrumentos:"]
    for i in range(len(INSTRUMENTOS)):
        t.append("    .byte " + ",".join("%d" % b for b in instrumento_bytes(i)))
    t.append("    .even")
    t.append("efectos_guiones:")
    for k in range(0x80 + N_MUESTRAS):
        t.append("    .long %s" % (("efecto_%02X" % k) if k in g else "0"))
    total = 0
    for k, (inst, filas, bucle) in sorted(g.items()):
        t.append("efecto_%02X:" % k)
        t.append("    .word %d, %d, %d" % (len(filas), 0xFFFF if bucle is None else bucle, inst))
        for fm, tl, at, n in filas:
            t.append("    .word %d; .byte %d, %d; .word %d" % (fm, tl, at, n))
        total += 6 + 6 * len(filas)
    resumen = "efectos: %d guiones, %d bytes (%s)" % (len(g), total, " ".join(
        "%02X:%d%s" % (k, len(f), "b" if b is not None else "") for k, (_, f, b) in sorted(g.items())))
    return t, resumen


# --------------------------------------------------------------------------------------------- muestras de la tienda

TIENDA_MUESTRAS = 0x650DA + 0xF42 - 0x54E00     # en el módulo 6: 4 muestras (largo.l, tasa.w, datos)
SILENCIO_TIENDA = 256                           # silencio en el que se queda el DAC al acabar cada una
# Nivel: en el port de PC un canal de Paula a tope queda a media escala y el MP3 a 0,75; aquí el MP3 va a tope.
NIVEL_TIENDA = 0.5 / 0.75


def tienda_dac(modulo, base6, detras, hasta, tasa, ganancia_db):
    """Las muestras $80-$83 de la tienda, a 8 bits sin signo a la mitad de la tasa del DAC (musica.s80 repite cada
    byte: las del juego van de 5 a 8,9 kHz). Las tres voces van en la ROM encima de las muestras del módulo, que con
    esto no se usan; la de la puerta, detrás de la música (detras, sin pasar de hasta). Devuelve (líneas de
    tablas.s: tienda_muestras, principio, vuelta y fin de cada una; [(dirección, bytes)]; resumen)."""
    k = NIVEL_TIENDA * 10 ** (ganancia_db / 20)
    a, sonidos, seg = TIENDA_MUESTRAS, [], []
    for _ in range(4):
        n, hz = int.from_bytes(modulo[a:a + 4], "big"), int.from_bytes(modulo[a + 4:a + 6], "big")
        x = [v - 256 if v > 127 else v for v in modulo[a + 6:a + 6 + n]]
        a += 6 + n
        hz = RELOJ_PAULA / (RELOJ_PSG // hz)
        paso = hz / (tasa / 2)                              # muestras de Paula por byte (< 1)
        assert 0 < paso < 1 and n < 0x10000
        y = bytearray()
        for i in range(int(n / paso)):                      # Paula mantiene cada muestra: media del tramo
            p, q = i * paso, (i + 1) * paso
            j = int(p)
            v = x[j] if q <= j + 1 or j + 1 >= n else (x[j] * (j + 1 - p) + x[j + 1] * (q - j - 1)) / paso
            y.append(max(0, min(255, round(128 + v * k))))
        y.extend(b"\x80" * (-len(y) % 256 + SILENCIO_TIENDA))
        sonidos.append(bytes(y))
        seg.append(n / hz)
    sitio, tope = (base6 + TIENDA_MUESTRAS + 255) & ~255, base6 + a
    trozos = []
    for y in sonidos[:3]:
        trozos.append((sitio, y))
        sitio += len(y)
    if sitio > tope:
        raise SystemExit("tienda: las voces no caben donde estaban sus muestras (sobran %d bytes)" % (sitio - tope))
    # la página de 512 KB en que acaba la música es la última que pone musica.c en el mapa: la puerta, en la misma
    fin = detras + len(sonidos[3])
    if detras % 256 or fin > hasta or (fin - 1) >> 19 != (detras - 1) >> 19:
        raise SystemExit("tienda: detrás de la música ($%06X) no caben los %d KB del sonido de la puerta" % (
            detras, len(sonidos[3]) // 1024))
    trozos.append((detras, sonidos[3]))
    t = ["    .section .rodata", "    .globl tienda_muestras", "    .even", "tienda_muestras:"]
    t += ["    .long 0x%X, 0x%X, 0x%X" % (p, p + len(y) - SILENCIO_TIENDA, p + len(y)) for p, y in trozos]
    return t, trozos, "tienda: muestras de %s s para el DAC (%d KB)" % (
        " ".join("%.2f" % s for s in seg), sum(map(len, sonidos)) // 1024)


# --------------------------------------------------------------------------------------- el original, para comparar

def original(m, k, hz_sal=22050, segundos=2.0):
    """El efecto k como sonaría en Paula (un canal, sin filtro), muestras -1..1."""
    n = int(hz_sal * segundos)
    out = [0.0] * n
    if k < 0x80:
        imgs, largo, bucle = simular_sintetico(m, k)
        base = base_ondas(m)
        seq = list(imgs)
        if bucle is not None:
            while len(seq) < 50 * segundos:
                seq += imgs[bucle:]
        pos = 0.0
        for t, (per, vol, off) in enumerate(seq[:int(50 * segundos)]):
            x = m.s8(base + off, 2 * largo)
            paso = RELOJ_PAULA / per / hz_sal
            for j in range(int(t * hz_sal / 50), min(n, int((t + 1) * hz_sal / 50))):
                out[j] = x[int(pos) % len(x)] / 128 * vol / 64
                pos += paso
    else:
        lc, size, per, dur, sin_limite = muestras(m)[k - 0x80]
        x = m.s8(lc, size)
        paso = RELOJ_PAULA / per / hz_sal
        fin = n if sin_limite else min(n, int(dur * hz_sal / 50))
        for j in range(fin):
            p = int(j * paso)
            if p >= size:
                break
            out[j] = x[p] / 128
    return out


def escribir_wav(ruta, x, hz):
    with wave.open(str(ruta), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(hz)
        w.writeframes(b"".join(struct.pack("<h", max(-32767, min(32767, int(v * 32767)))) for v in x))


if __name__ == "__main__":
    m = Imagen(Path(sys.argv[1]).read_bytes())
    if len(sys.argv) > 3 and sys.argv[2] == "--wav":
        d = Path(sys.argv[3])
        d.mkdir(parents=True, exist_ok=True)
        for k in list(range(N_SINT)) + list(range(0x80, 0x80 + N_MUESTRAS)):
            escribir_wav(d / ("efecto_%02X.wav" % k), original(m, k), 22050)
    else:
        for k, (inst, filas, bucle) in sorted(guiones(m).items()):
            print("%02X inst %d, %d imágenes%s: %s" % (k, inst, len(filas), "" if bucle is None else " bucle %d" % bucle,
                  " ".join("%04X/%d/%d/%d" % f for f in filas[:12])))
