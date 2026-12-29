#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Imágenes perdidas y reparto de la carga con las partidas grabadas (md/PLAN-FLUIDEZ.md).

Dos modos:
  fijo (por defecto): ROM de depuración; la partida es la del Amiga paso a paso (la misma con cualquier ROM), se mide el
       trabajo de cada paso y las imágenes perdidas en NTSC se calculan con un modelo de la temporización. Sirve para
       comparar dos ROM (--comparar) y para ver cuánto se gana.
  real: ROM normal a velocidad de consola (--cobrar-drv --ntsc). Cuenta las VBL de más de verdad, pero la partida se
       desvía de la grabación y dos ROM no juegan lo mismo (el nivel 5 da entre 20 y 29 % según la ROM).
Las ROM van sin sonido ni intro (el banco no emula el Z80). Solo cuentan los pasos de partida (tras la imagen 1200 y
con 12 objetos o más).

Con --memoria (modo fijo) vuelca además la memoria del juego cada 33 pasos (al acabar el paso); --comparar la compara con la de la otra
ETIQUETA (salvo la pila, las pantallas, la copia del mapa que el controlador usa de borrador y los saltos a enganches).

uso: python -I medicion/medir.py [partida...] [--modo fijo|real] [--nombre ETIQUETA] [--comparar ETIQUETA] [--reparto]
     [--memoria]
     partidas: de ../Xenon2-Enhanced-Recomp/tests/replays, sin .txt (por defecto, las de PARTIDAS)
Resultados en medicion/salida/medir/ETIQUETA/ (fuera de git). La ROM de la medida va a una carpeta temporal.
"""
import argparse
import json
import math
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / "out" / "banco68k" / "banco.exe"
ASSETS = ROOT.parent / "build" / "recompdata" / "assets"
REPLAYS = ROOT.parent / "Xenon2-Enhanced-Recomp" / "tests" / "replays"
SGDK = ROOT.parent / "deps-md" / "sgdk"
IMAGEN = 488 * 262                      # ciclos de una imagen NTSC
MUSICA = 1 / 0.962                      # el Z80 leyendo la música de la ROM se lleva ~4 % (estimación)
EFECTOS_POR_PASO = 7200                 # música y efectos: reserva de 2000 ciclos por imagen, 3,6 imágenes
POR_IMAGEN = (8, 11, 12, 13, 22, 23)    # zonas que van por imagen (en el modo fijo se escalan a 3,6 imágenes)
PARTIDAS = ["level1_play", "level2", "level3", "level4", "level5", "boss1", "level4_boss",
            "level1_flood", "level2_flood", "level4_flood"]
# En esta avalancha el juego original se queda en un bucle sin fin (listas de objetos rotas) en la imagen 1520; si el
# bucle es del controlador, que no gasta tiempo del juego, el banco no acabaría nunca.
FRAMES_MAX = {"level1_flood": 1519}

# Zonas de código: rangos del juego (dirección del Amiga = la de la ROM) y símbolos del controlador.
ZONAS_JUEGO = [(0x200, 0x400, 16), (0x2034, 0x205E, 18), (0x212, 0x218, 18), (0x9600, 0x98F6, 3), (0x362E, 0x3656, 4),
               (0x3656, 0x367E, 5), (0x34EA, 0x3518, 6), (0x22DA, 0x2400, 7), (0x19F00, 0x1B800, 8), (0x1A15E, 0x1B216, 25), (0x1B536, 0x1B53E, 26), (0x3554, 0x35D2, 28),
               (0x2C5A, 0x2C92, 17), (0x3052, 0x30DE, 21), (0x200A, 0x2034, 21), (0x5550, 0x556C, 21), (0x683C, 0x6862, 29), (0x3286, 0x32AA, 29), (0x20C2, 0x22DA, 22)]
ZONAS_CTRL = {
    0: ["eng_colision_c", "colision_lineal", "idx_hacer", "idx_anadir", "idx_bandas", "idx_uno", "idx_masc", "idx_salto", "idx_sig"], 2: ["eng_curva_c"], 18: ["eng_ocio_c"],
    9: ["mapa_presentar", "tile_hueco", "tile_dinamico", "tile_subir", "mapa_fila_s", "mapa_foto_s", "mapa_escribir_fila"], 10: ["hueco_subir", "bob_hueco_lento", "dma_vram"], 11: ["sat_interpolar", "sat_copiar"],
    12: ["escena_imagen", "estrellas_avanzar"],
    13: ["marcador_presentar", "escena_cada_imagen", "escena_paleta", "marcador_celda_s", "marcador_prueba", "marcador_cifra", "eng_marcador_energia_c", "barra_columnas",
         "int_imagen", "imagen_entrada", "imagen_tecla", "reloj_imagen", "imagen_vdp"],
    14: ["bob_preparar", "bloque_preparar"],
    15: ["escena_lista.part.0", "escena_lista", "escena_empezar", "escena_tiles", "escena_cambio"],
    23: ["musica_imagen", "efectos_imagen", "sonido_imagen"], 24: ["cont_paso", "cont_pintar", "cont_celda"],
    4: ["eng_formaciones_c", "formacion_buscar"], 27: ["cobro_sucesos", "cobro_formaciones", "cobro_colision", "cobro_dib1", "cobro_dib2", "cobro_dib3", "cobro_dib4", "cobro_dib5", "cobro_dib6", "cobro_dib7"], 28: ["eng_sucesos_c", "eng_sucesos_mov"], 21: ["eng_nave_c", "eng_nave_caja_c"],
    29: ["eng_cuenta_c"]}
NOMBRES = {0: "colisiones de punto", 1: "lista de sprites", 2: "mover objetos", 3: "guion de trayectorias", 4: "formaciones",
           5: "bucles de listas", 6: "caja de objeto", 7: "estrellas", 8: "motor de sonido", 9: "mapa",
           10: "subir patrones", 11: "interpolar", 12: "escena_imagen", 13: "marcador/entrada", 14: "bobs lentos",
           15: "preparar escena", 16: "apuntar objetos", 17: "animación", 19: "resto del juego",
           20: "resto del controlador", 21: "caja contra lista", 22: "VBL del juego", 23: "música/efectos", 24: "contador", 25: "música del Amiga", 26: "espera de Paula",
           27: "cobro (depuración)", 28: "tablas de sucesos",
           29: "contar enemigos"}


def run(cmd, log):
    with open(log, "wb") as f:
        r = subprocess.run([str(c) for c in cmd], stdout=f, stderr=subprocess.STDOUT, cwd=ROOT, timeout=240)
    if r.returncode:
        sys.exit("falló (ver %s): %s" % (log, " ".join(str(c) for c in cmd)))


def construir(rom_dir, log, extra):
    rom_dir.mkdir(parents=True, exist_ok=True)
    (rom_dir / "x2md.bin").unlink(missing_ok=True)      # si falla, no se mide la vieja
    run([sys.executable, "-I", ROOT / "md" / "construir.py", "--assets", ASSETS, "--sin-sonido", "--sin-intro",
         *extra, "--out", rom_dir], log)


def banco_al_dia(log):
    fuentes = [ROOT / "herramientas" / "banco68k" / n for n in ("banco.c", "vdp_md.c")]
    if not EXE.exists() or EXE.stat().st_mtime < max(f.stat().st_mtime for f in fuentes):
        run([sys.executable, "-I", ROOT / "herramientas" / "banco68k" / "build.py"], log)


def rangos(rom_dir, salida):
    nm = SGDK / "bin" / "nm.exe"
    r = subprocess.run([str(nm), "-n", str(rom_dir / "x2md.elf")], capture_output=True, text=True)
    if r.returncode:
        sys.exit("nm falló: " + r.stderr)
    sym = [(int(p[0], 16), p[2]) for p in (l.split() for l in r.stdout.splitlines()) if len(p) == 3 and p[1] in "tT"]
    ctrl = next(int(l.split()[1], 16) for l in (rom_dir / "ganchos.txt").read_text().splitlines()
                if l.startswith("controlador "))
    dire = {}
    for i, (a, n) in enumerate(sym[:-1]):
        if a >= ctrl:
            # (los cobros de dentro de una función no la parten: cobro.inc)
            dire.setdefault(n, (a, next((b for b, m in sym[i + 1:] if b > a and
                                         (n.startswith("cobro_") or not m.startswith(("cobro_", "sigue_")))), a)))
    lineas = ["r 0 400000 19", "r %x %x 20" % (ctrl, ctrl + 0x20000)]
    lineas += ["r %x %x %d" % z for z in ZONAS_JUEGO]
    if "lista_cargar" in dire:                          # objetos.s entero, menos sat_interpolar y lo que va detrás
        lineas += ["r %x %x 1" % (dire["lista_cargar"][0], dire["sat_interpolar"][0])]
    if "eng_listas_c" in dire:                          # mover.s entero
        lineas += ["r %x %x 2" % (dire["eng_listas_c"][0], dire["mover_fin"][0])]
    lineas += ["r %x %x %d" % (dire[n] + (z,)) for z, ns in ZONAS_CTRL.items() for n in ns if n in dire]
    lineas += ["r %x %x 27" % d for n, d in dire.items() if n.startswith("cobro_")]
    salida.write_text("\n".join(lineas) + "\n")


def medir(nombre, rom_dir, partes, salida, frames, modo, memoria):
    out = salida / (nombre + ".txt")
    ritmo = ["--cobrar-drv", "--ntsc"] if modo == "real" else []
    run([EXE, "--consola", *ritmo, "--ciclos", "488", "--ganchos", rom_dir / "ganchos.txt",
         "--assets", ASSETS, "--rom", rom_dir / "x2md.bin", "--mapa", ROOT / "out" / "md" / "consola" / "mapa_banco.txt",
         "--guion", REPLAYS / (nombre + ".txt"), "--frames", min(frames, FRAMES_MAX.get(nombre, frames)), "--partes", partes, out,
         *(["--volcar-pasos", "33:%s" % (salida / "mem" / nombre)] if memoria else [])], salida / (nombre + ".log"))
    return out


def leer(fichero, modo, sin_zonas=()):
    """Pasos de partida: imagen, imágenes, VBL del juego y de más, ciclos por zona, objetos y trabajo en ciclos."""
    pasos, t_antes = [], None
    for linea in open(fichero):
        v = list(map(int, linea.split()))
        f, d, vdp, zonas, objetos, t, pide = v[0], v[1], v[4], v[6:38], v[46:51], v[51], (v[52] + 1) // 2
        vbl = ((t - t_antes) & 0xFFFF) // 2 if t_antes is not None else 0
        t_antes = t
        if f <= 1200 or d < 2 or d > 12 or sum(objetos) < 12 or max(objetos) >= 300 or not 0 < vbl <= 30:
            # (300: el banco deja de recorrer una lista a medio cambiar)
            continue
        zonas[18] = 0                                   # la espera no es trabajo
        if modo == "fijo":
            zonas[27] = 0                               # el cálculo del cobro solo está en la de depuración
            for k in sin_zonas:                         # lo que la ROM normal ya no hace (ajustes.txt)
                zonas[k] = 0
        if modo == "fijo":
            zonas[7] = 0                                # las estrellas solo cuestan así en la ROM de depuración
            for k in POR_IMAGEN:
                zonas[k] = int(zonas[k] * 3.6 / d)
        pasos.append(dict(f=f, d=d, vbl=vbl, perdidas=max(0, vbl - pide), zonas=zonas, n=sum(objetos),
                          objetos=objetos, carga=sum(zonas) + vdp))
    return pasos


def modelo(pasos):
    """Imágenes perdidas en NTSC con los trabajos medidos: cada paso tarda lo que su trabajo y no antes de sus 3 VBL
    del juego (5 de cada 6 imágenes). Devuelve (% de imágenes perdidas, % de pasos tarde, peor retraso)."""
    vbl = lambda t: t - t // 6
    libre, visto, tarde, perdidas, peor = 0.0, 0, 0, 0, 0
    for p in pasos:
        libre = max(libre, visto) + (p["carga"] * MUSICA + EFECTOS_POR_PASO) / IMAGEN
        a_tiempo = visto + 1
        while vbl(a_tiempo) - vbl(visto) < 3:
            a_tiempo += 1
        real = max(a_tiempo, math.ceil(libre - 1e-9))
        if real > a_tiempo:
            tarde += 1
            perdidas += real - a_tiempo
            peor = max(peor, real - a_tiempo)
        visto = real
    return 100 * perdidas / visto, 100 * tarde / len(pasos), peor


def resumen(nombre, pasos, modo):
    if not pasos:
        print("%-13s sin pasos de partida" % nombre)
        return
    n = len(pasos)
    carga = sorted(p["carga"] for p in pasos)
    if modo == "fijo":
        perd, tarde, peor = modelo(pasos)
    else:
        vbl = sum(p["vbl"] for p in pasos)
        perd = 100 * sum(p["perdidas"] for p in pasos) / vbl
        tarde = 100 * sum(p["perdidas"] > 0 for p in pasos) / n
        peor = max(p["perdidas"] for p in pasos)
    print("%-13s pasos %4d  perdidas %5.1f%%  pasos tarde %5.1f%%  peor %d  carga media %6d p99 %6d máx %7d  "
          "objetos máx %3d" % (nombre, n, perd, tarde, peor, sum(carga) // n, carga[n * 99 // 100], carga[-1],
                               max(p["n"] for p in pasos)))


def comparar(nombre, pasos, otros, etiqueta):
    """Comprueba que es la misma partida que en ETIQUETA (mismos pasos y objetos) y dice cuánto cambia el trabajo."""
    a, b = [(p["f"], p["objetos"]) for p in pasos], [(p["f"], p["objetos"]) for p in otros]
    if a != b:
        k = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
        print("%-13s NO es la misma partida que %s (se separan en el paso %d, imagen %s)" % (
            nombre, etiqueta, k, a[k][0] if k < len(a) else "-"))
        return
    dif = sum(p["carga"] - q["carga"] for p, q in zip(pasos, otros)) // len(pasos)
    zonas = [sum(p["zonas"][k] - q["zonas"][k] for p, q in zip(pasos, otros)) // len(pasos) for k in range(32)]
    print("%-13s misma partida que %s; trabajo medio %+d ciclos por paso:" % (nombre, etiqueta, dif),
          ", ".join("%s %+d" % (NOMBRES.get(k, str(k)), z) for k, z in sorted(enumerate(zonas), key=lambda kz: kz[1])
                    if abs(z) >= 500))


# Zonas de la memoria del juego que no se comparan: pila, pantallas, copia del mapa del segundo jugador (la consola la
# usa de borrador para sus escenas).
SIN_COMPARAR = ((0x43000, 0x43600), (0x44000, 0x54E00), (0x3BCAC, 0x3BCAC + 12000),
                (0x4FA, 0x9FA),       # copia del marcador (píxeles): ahí va el índice de colisiones
                (0x7FDE0, 0x7FE00))   # pila del arranque de la consola


def huecos_rom(rom_dir):
    """Trozos de la ROM con los gráficos originales donde ahora van patrones convertidos (construir.py)."""
    f = rom_dir / "obj_port" / "huecos.txt"
    return [tuple(int(x, 16) for x in l.split()) for l in open(f, encoding="ascii")] if f.exists() else []


def tapar_huecos(volcado, huecos, bases):
    """El volcado (direcciones del Amiga) con los huecos a cero. El módulo cargado, por la capa lejana de su cabecera."""
    v = bytearray(volcado)
    lejana = int.from_bytes(v[0x54E01:0x54E04], "big")
    base = max((b for b in bases if b <= lejana), default=None)
    for lo, hi in huecos:
        if hi <= 0x54E00:
            v[lo:hi] = bytes(hi - lo)
        elif base is not None and base <= lo < base + len(v) - 0x54E00:
            lo, hi = lo - base + 0x54E00, min(hi - base + 0x54E00, len(v))
            v[lo:hi] = bytes(hi - lo)
    return bytes(v)


def comparar_memoria(nombre, salida, otra, huecos):
    bases = sorted(json.loads((ROOT / "out/md/consola/consola.json").read_text(encoding="ascii"))["rom_base"].values())
    mios = sorted(salida.glob("mem/%s_*.bin" % nombre), key=lambda f: int(f.stem.rsplit("_", 1)[1]))
    n = 0
    for f in mios:
        g = otra / "mem" / f.name
        if not g.exists():
            continue
        a, b = (tapar_huecos(x.read_bytes(), huecos, bases) for x in (f, g))
        n += 1
        for base in range(0, len(a), 4096):
            if a[base:base + 4096] == b[base:base + 4096]:
                continue
            for i in range(base, min(base + 4096, len(a))):
                if a[i] == b[i] or any(lo <= i < hi for lo, hi in SIN_COMPARAR):
                    continue
                j = i & ~1          # el destino de un jsr o jmp a un enganche ($4EB8, $4EB9, $4EF9) cambia al construir
                if a[j - 2:j] in (b"\x4e\xb8", b"\x4e\xb9", b"\x4e\xf9") or a[j - 4:j - 2] in (b"\x4e\xb9", b"\x4e\xf9"):
                    continue
                print("%-13s MEMORIA DISTINTA en %s: $%06X (%02X, antes %02X)" % (nombre, f.name, i, a[i], b[i]))
                return
    if n:
        print("%-13s memoria del juego idéntica en %d volcados" % (nombre, n))


def reparto(datos, minimo=130):
    sel = [(n, [p for p in d if p["n"] >= minimo]) for n, d in datos]
    sel = [(n, d) for n, d in sel if len(d) >= 20]
    if not sel:
        return
    print("\nCiclos por paso con %d objetos o más" % minimo)
    print("%-22s" % "", *["%12s" % n[:12] for n, _ in sel])
    print("%-22s" % "pasos", *["%12d" % len(d) for _, d in sel])
    medias = {k: [sum(p["zonas"][k] for p in d) // len(d) for _, d in sel] for k in range(32) if k != 18}
    for k in sorted(medias, key=lambda k: -sum(medias[k])):
        if max(medias[k]):
            print("%-22s" % NOMBRES.get(k, str(k)), *["%12d" % x for x in medias[k]])
    print("%-22s" % "TOTAL", *["%12d" % sum(v[i] for v in medias.values()) for i in range(len(sel))])


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("partidas", nargs="*", default=PARTIDAS)
    ap.add_argument("--rom", help="carpeta con x2md.bin, x2md.elf y ganchos.txt ya construidos (con su modo)")
    ap.add_argument("--modo", choices=("fijo", "real"), default="fijo")
    ap.add_argument("--comparar", help="ETIQUETA de otra medida del modo fijo: misma partida y diferencia de trabajo")
    ap.add_argument("--extra", default="", help="opciones de construir.py, separadas por comas (p. ej. --contador)")
    ap.add_argument("--nombre", default="actual")
    ap.add_argument("--paralelo", type=int, default=4)
    ap.add_argument("--frames", type=int, default=5500)
    ap.add_argument("--reparto", action="store_true", help="tabla de ciclos por zona en los pasos con muchos objetos")
    ap.add_argument("--memoria", action="store_true", help="modo fijo: vuelca la memoria del juego cada 33 pasos")
    ap.add_argument("--solo-leer", action="store_true", help="resume los resultados que ya hay en ETIQUETA")
    args = ap.parse_args()
    salida = ROOT / "medicion" / "salida" / "medir" / args.nombre
    salida.mkdir(parents=True, exist_ok=True)
    if not args.solo_leer:
        banco_al_dia(salida / "banco.log")
        if args.rom:
            rom_dir = Path(args.rom).resolve()
        else:
            rom_dir = Path(tempfile.gettempdir()) / "x2md_medir" / args.nombre
            construir(rom_dir, salida / "construir.log",
                      (["--depurar"] if args.modo == "fijo" else []) + [x for x in args.extra.split(",") if x])
        print("ROM de la medida: %s" % (rom_dir / "x2md.bin"))
        partes = salida / "rangos.txt"
        rangos(rom_dir, partes)
        with ThreadPoolExecutor(args.paralelo) as ex:
            if args.memoria:
                (salida / "mem").mkdir(exist_ok=True)
                for f in (salida / "mem").glob("*.bin"):
                    f.unlink()
            list(ex.map(lambda p: medir(p, rom_dir, partes, salida, args.frames, args.modo, args.memoria),
                        args.partidas))
        (salida / "modo.txt").write_text(args.modo)
        aj = rom_dir / "ajustes.txt"
        (salida / "ajustes.txt").write_text(aj.read_text() if aj.exists() else "")
    modo = (salida / "modo.txt").read_text() if (salida / "modo.txt").exists() else args.modo
    def sin_zonas(carpeta):
        f = carpeta / "ajustes.txt"
        return [int(l.split()[1]) for l in f.read_text().splitlines() if l.startswith("sin_zona ")] if f.exists() else []

    datos = [(p, leer(salida / (p + ".txt"), modo, sin_zonas(salida))) for p in args.partidas]
    for nombre, pasos in datos:
        resumen(nombre, pasos, modo)
    if args.comparar:
        otra = salida.parent / args.comparar
        for nombre, pasos in datos:
            comparar(nombre, pasos, leer(otra / (nombre + ".txt"), modo, sin_zonas(otra)), args.comparar)
            comparar_memoria(nombre, salida, otra, sorted(set(huecos_rom(rom_dir) + huecos_rom(
                Path(tempfile.gettempdir()) / "x2md_medir" / args.comparar))))
    if args.reparto:
        reparto(datos)


if __name__ == "__main__":
    main()
