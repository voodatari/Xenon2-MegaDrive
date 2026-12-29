#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Imágenes perdidas y reparto de la carga, a velocidad de consola (NTSC), con las partidas grabadas.

Construye (o usa) una ROM normal sin sonido ni intro, la pasa por el banco (`--cobrar-drv --ntsc --partes`) con cada
partida y resume. Una imagen perdida = una VBL del juego de más en un paso (PLAN-FLUIDEZ.md). Solo cuentan los pasos de
partida (tras la imagen 1200 y con 12 objetos o más).

uso: python -I medicion/medir.py [partida...] [--rom DIR] [--nombre ETIQUETA] [--paralelo N] [--reparto]
     partidas: de ../Xenon2-Enhanced-Recomp/tests/replays, sin .txt (por defecto, las de PARTIDAS)
Resultados en medicion/salida/medir/ETIQUETA/ (fuera de git). La ROM de la medida va a una carpeta temporal.
"""
import argparse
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
PARTIDAS = ["level1_play", "level2", "level3", "level4", "level5", "boss1", "level4_boss",
            "level1_flood", "level2_flood", "level4_flood"]

# Zonas de código: rangos del juego (dirección del Amiga = la de la ROM) y símbolos del controlador.
ZONAS_JUEGO = [(0x200, 0x400, 16), (0x2034, 0x205E, 18), (0x212, 0x218, 18), (0x9600, 0x98F6, 3), (0x362E, 0x3656, 4),
               (0x3656, 0x367E, 5), (0x34EA, 0x3518, 6), (0x22DA, 0x2400, 7), (0x19F00, 0x1B800, 8),
               (0x2C5A, 0x2C92, 17), (0x3052, 0x30DE, 21), (0x200A, 0x2034, 21), (0x20C2, 0x22DA, 22)]
ZONAS_CTRL = {
    0: ["eng_colision_c"], 1: ["objetos_lista"], 2: ["eng_curva_c"], 18: ["eng_ocio_c"],
    9: ["mapa_presentar", "tile_hueco"], 10: ["hueco_subir", "bob_hueco_lento", "dma_vram"], 11: ["sat_interpolar"],
    12: ["escena_imagen", "estrellas_avanzar"],
    13: ["marcador_presentar", "escena_cada_imagen", "escena_paleta", "marcador_celda_s", "marcador_prueba",
         "int_imagen", "imagen_entrada", "imagen_tecla", "reloj_imagen", "imagen_vdp"],
    14: ["bob_preparar", "bloque_preparar"],
    15: ["escena_lista.part.0", "escena_lista", "escena_empezar", "escena_tiles", "escena_cambio"],
    23: ["musica_imagen", "efectos_imagen", "sonido_imagen"]}
NOMBRES = {0: "colisiones de punto", 1: "lista de sprites", 2: "curvas", 3: "guion de trayectorias", 4: "formaciones",
           5: "bucles de listas", 6: "caja de objeto", 7: "estrellas", 8: "motor de sonido", 9: "mapa",
           10: "subir patrones", 11: "interpolar", 12: "escena_imagen", 13: "marcador/entrada", 14: "bobs lentos",
           15: "preparar escena", 16: "apuntar objetos", 17: "animación", 19: "resto del juego",
           20: "resto del controlador", 21: "caja contra lista", 22: "VBL del juego", 23: "música/efectos"}


def run(cmd, log):
    with open(log, "wb") as f:
        r = subprocess.run([str(c) for c in cmd], stdout=f, stderr=subprocess.STDOUT, cwd=ROOT)
    if r.returncode:
        sys.exit("falló (ver %s): %s" % (log, " ".join(str(c) for c in cmd)))


def construir(rom_dir, log):
    rom_dir.mkdir(parents=True, exist_ok=True)
    (rom_dir / "x2md.bin").unlink(missing_ok=True)      # si falla, no se mide la vieja
    run([sys.executable, "-I", ROOT / "md" / "construir.py", "--assets", ASSETS, "--sin-sonido", "--sin-intro",
         "--out", rom_dir], log)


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
            dire.setdefault(n, (a, sym[i + 1][0]))
    lineas = ["r 0 400000 19", "r %x %x 20" % (ctrl, ctrl + 0x20000)]
    lineas += ["r %x %x %d" % z for z in ZONAS_JUEGO]
    lineas += ["r %x %x %d" % (dire[n] + (z,)) for z, ns in ZONAS_CTRL.items() for n in ns if n in dire]
    salida.write_text("\n".join(lineas) + "\n")


def medir(nombre, rom_dir, partes, salida, frames):
    out = salida / (nombre + ".txt")
    run([EXE, "--consola", "--cobrar-drv", "--ntsc", "--ciclos", "488", "--ganchos", rom_dir / "ganchos.txt",
         "--assets", ASSETS, "--rom", rom_dir / "x2md.bin", "--mapa", ROOT / "out" / "md" / "consola" / "mapa_banco.txt",
         "--guion", REPLAYS / (nombre + ".txt"), "--frames", frames, "--partes", partes, out], salida / (nombre + ".log"))
    return out


def leer(fichero):
    """Pasos de partida: (imagen, imágenes, VBL del juego, VBL de más, zonas, objetos, carga en ciclos)."""
    pasos, t_antes = [], None
    for linea in open(fichero):
        v = list(map(int, linea.split()))
        f, d, zonas, objetos, t, pide = v[0], v[1], v[6:38], v[46:51], v[51], (v[52] + 1) // 2
        vbl = ((t - t_antes) & 0xFFFF) // 2 if t_antes is not None else 0
        t_antes = t
        if f <= 1200 or d < 2 or d > 12 or sum(objetos) < 12 or max(objetos) >= 300 or not 0 < vbl <= 30:
            # (300: el banco deja de recorrer una lista a medio cambiar)
            continue
        pasos.append(dict(f=f, d=d, vbl=vbl, perdidas=max(0, vbl - pide), zonas=zonas, n=sum(objetos),
                          carga=sum(zonas) - zonas[18]))
    return pasos


def resumen(nombre, pasos):
    if not pasos:
        print("%-13s sin pasos de partida" % nombre)
        return
    n = len(pasos)
    vbl = sum(p["vbl"] for p in pasos)
    perd = sum(p["perdidas"] for p in pasos)
    hist = {}
    for p in pasos:
        hist[p["d"]] = hist.get(p["d"], 0) + 1
    carga = sorted(p["carga"] for p in pasos)
    print("%-13s pasos %4d  perdidas %5.1f%% (%4d)  pasos tarde %5.1f%%  peor %d  carga media %6d p99 %6d  "
          "objetos máx %3d  imágenes/paso %s" % (
              nombre, n, 100 * perd / vbl, perd, 100 * sum(p["perdidas"] > 0 for p in pasos) / n,
              max(p["perdidas"] for p in pasos), sum(carga) // n, carga[n * 99 // 100], max(p["n"] for p in pasos),
              " ".join("%d:%d" % kv for kv in sorted(hist.items()))))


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
    ap.add_argument("--rom", help="carpeta con x2md.bin, x2md.elf y ganchos.txt ya construidos")
    ap.add_argument("--nombre", default="actual")
    ap.add_argument("--paralelo", type=int, default=4)
    ap.add_argument("--frames", type=int, default=5500)
    ap.add_argument("--reparto", action="store_true", help="tabla de ciclos por zona en los pasos con muchos objetos")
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
            construir(rom_dir, salida / "construir.log")
        print("ROM de la medida: %s" % (rom_dir / "x2md.bin"))
        partes = salida / "rangos.txt"
        rangos(rom_dir, partes)
        with ThreadPoolExecutor(args.paralelo) as ex:
            list(ex.map(lambda p: medir(p, rom_dir, partes, salida, args.frames), args.partidas))
    datos = [(p, leer(salida / (p + ".txt"))) for p in args.partidas]
    for nombre, pasos in datos:
        resumen(nombre, pasos)
    if args.reparto:
        reparto(datos)


if __name__ == "__main__":
    main()
