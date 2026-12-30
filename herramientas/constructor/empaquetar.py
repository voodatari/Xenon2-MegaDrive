#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Arma el paquete del constructor de la ROM (Windows 64): out/constructor/x2md-builder-VERSION-windows.zip.

Lleva la ventana (SDL3, pintada por software), el importador de discos, el Python incrustado, el gcc de 68000 de SGDK
y los fuentes del port. Ningún dato del juego: antes de cerrar el ZIP se comprueba.

uso: python -I herramientas/constructor/empaquetar.py
(deja el exe x2md-builder.exe; los textos del paquete van en inglés)
(necesita ../deps/{zig,sdl3,python} y ../deps-md/sgdk junto al repositorio, o X2MD_DEPS y X2MD_DEPS_MD)
"""
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
DEPS = Path(os.environ.get("X2MD_DEPS", ROOT.parent / "deps"))
DEPS_MD = Path(os.environ.get("X2MD_DEPS_MD", ROOT.parent / "deps-md"))
ZIG = DEPS / "zig" / "zig.exe"
SGDK = DEPS_MD / "sgdk"
VERSION = (ROOT / "md" / "VERSION").read_text(encoding="ascii").strip()
SALIDA = ROOT / "out" / "constructor"
PAQUETE = SALIDA / ("x2md-builder-" + VERSION)


def run(cmd, **kw):
    r = subprocess.run([str(c) for c in cmd], **kw)
    if r.returncode:
        raise SystemExit("falló: " + " ".join(str(c) for c in cmd))


def copiar(origen, destino):
    destino.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(origen, destino)


def arbol(origen, destino):
    shutil.copytree(origen, destino, ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))


def compilar():
    obj = SALIDA / "obj"
    obj.mkdir(parents=True, exist_ok=True)
    imp = ROOT / "herramientas" / "import"
    inc = ["-I", ROOT / "herramientas", "-I", imp, "-I", imp / "externo", "-I", imp / "externo" / "puff",
           "-I", DEPS / "sdl3" / "include"]
    fuentes = [p for p in sorted(imp.glob("*.cpp")) if p.name not in ("cdtv_game.cpp", "retail_protection.cpp")]
    fuentes += [HERE / "constructor.cpp", HERE / "sin_cdtv.cpp"]
    objs = []
    for f in fuentes:
        o = obj / (f.stem + ".o")
        run([ZIG, "c++", "-std=c++20", "-O2", '-DX2MD_VERSION="%s"' % VERSION, *inc, "-c", f, "-o", o])
        objs.append(o)
    run([ZIG, "cc", "-O2", "-c", imp / "externo" / "puff" / "puff.c", "-o", obj / "puff.o"])
    for n in ("ui2d", "ui2d_fonts"):
        run([ZIG, "cc", "-O2", "-c", HERE / "ui2d" / (n + ".c"), "-o", obj / (n + ".o")])
        objs.append(obj / (n + ".o"))
    run([ZIG, "rc", "/fo", obj / "constructor.res", "constructor.rc"], cwd=HERE)
    run([ZIG, "c++", "-O2", "-s", *objs, obj / "puff.o", obj / "constructor.res", DEPS / "sdl3" / "lib" / "libSDL3.dll.a",
         "-Wl,--subsystem,windows", "-o", PAQUETE / "x2md-builder.exe"])
    musica = ROOT / "herramientas" / "musica"
    run([ZIG, "cc", "-O2", "-s", "-std=c11", "-I", musica / "third_party" / "minimp3", musica / "mp3_dac.c", "-o",
         PAQUETE / "mp3_dac.exe"])
    for sobra in PAQUETE.glob("*.pdb"):
        sobra.unlink()


def main():
    if PAQUETE.exists():
        shutil.rmtree(PAQUETE)
    PAQUETE.mkdir(parents=True)
    compilar()
    copiar(DEPS / "sdl3" / "bin" / "SDL3.dll", PAQUETE / "SDL3.dll")
    arbol(DEPS / "python", PAQUETE / "python")
    # del SGDK, solo lo que usa construir.py
    for n in ("gcc.exe", "cc1.exe", "as.exe", "ld.exe", "nm.exe", "objcopy.exe", "sjasm.exe"):
        copiar(SGDK / "bin" / n, PAQUETE / "m68k" / "bin" / n)
    for dll in (SGDK / "bin").glob("*.dll"):
        copiar(dll, PAQUETE / "m68k" / "bin" / dll.name)
    copiar(SGDK / "lib" / "libgcc.a", PAQUETE / "m68k" / "lib" / "libgcc.a")
    proyecto = PAQUETE / "project"
    copiar(ROOT / "md" / "construir.py", proyecto / "md" / "construir.py")
    copiar(ROOT / "md" / "VERSION", proyecto / "md" / "VERSION")
    copiar(ROOT / "md" / "megablast.ref", proyecto / "md" / "megablast.ref")    # huella de la música (sin sonido)
    arbol(ROOT / "md" / "gen", proyecto / "md" / "gen")
    arbol(ROOT / "md" / "port", proyecto / "md" / "port")
    arbol(ROOT / "herramientas" / "recomp", proyecto / "herramientas" / "recomp")
    copiar(HERE / "accesos.zip", proyecto / "accesos.zip")
    copiar(HERE / "README.txt", PAQUETE / "README.txt")
    lic = PAQUETE / "licenses"
    copiar(ROOT / "LICENSE", lic / "GPL-3.0.txt")
    copiar(DEPS / "sdl3" / "LICENSE.txt", lic / "SDL3.txt")
    copiar(SGDK / "license.txt", lic / "SGDK.txt")
    copiar(SGDK / "COPYING.RUNTIME", lic / "GCC-runtime-exception.txt")
    copiar(ROOT / "herramientas" / "import" / "externo" / "puff" / "LICENSE", lic / "puff.txt")
    copiar(HERE / "THIRD-PARTY.txt", lic / "THIRD-PARTY.txt")
    copiar(HERE / "ui2d" / "NOTICES.md", lic / "ui2d.txt")
    # nada del juego dentro: ni discos, ni imágenes, ni música, ni ROMs
    malos = [p for p in PAQUETE.rglob("*") if p.suffix.lower() in
             (".adf", ".adz", ".dms", ".ipf", ".lha", ".mp3", ".wav", ".bin", ".png", ".smd", ".rom", ".sav")]
    if malos:
        raise SystemExit("hay ficheros que no pueden ir: " + ", ".join(str(p) for p in malos[:5]))
    zipf = SALIDA / (PAQUETE.name + "-windows.zip")
    with zipfile.ZipFile(zipf, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in sorted(PAQUETE.rglob("*")):
            if p.is_file():
                z.write(p, Path(PAQUETE.name) / p.relative_to(PAQUETE))
    print("%s: %.1f MB" % (zipf, zipf.stat().st_size / 1048576))


if __name__ == "__main__":
    main()
