#!/usr/bin/env python3
"""Compila la ROM de Mega Drive con el gcc de SGDK (sin su librería).

uso: python -I md/build.py [--sgdk DIR] [--out DIR]

SGDK se busca en ../deps-md/sgdk (junto a la carpeta del proyecto) o en la variable X2MD_SGDK.
Salida: out/x2md.elf y out/x2md.bin (con la suma de control de la cabecera puesta). out/ no va al repo.
"""
import argparse
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DEFAULT_SGDK = Path(os.environ.get("X2MD_SGDK", ROOT.parent / "deps-md" / "sgdk"))

CFLAGS = ["-m68000", "-O2", "-g", "-fomit-frame-pointer", "-ffreestanding", "-fno-builtin", "-nostdlib",
          "-Wall", "-Wextra", "-std=gnu11", "-ffunction-sections", "-fdata-sections"]


ENV = dict(os.environ)


def run(cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, env=ENV)
    if r.returncode:
        sys.stderr.write(r.stdout + r.stderr)
        raise SystemExit("falló: " + " ".join(str(c) for c in cmd[:3]))
    if r.stderr.strip():
        sys.stderr.write(r.stderr)


def fix_checksum(rom: bytearray):
    if len(rom) & 1:
        rom.append(0)
    s = 0
    for o in range(0x200, len(rom), 2):
        s = (s + ((rom[o] << 8) | rom[o + 1])) & 0xFFFF
    rom[0x18E:0x190] = s.to_bytes(2, "big")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sgdk", default=str(DEFAULT_SGDK))
    ap.add_argument("--out", default=str(ROOT / "out"))
    args = ap.parse_args()
    bin_dir = Path(args.sgdk) / "bin"
    gcc, objcopy = bin_dir / "gcc.exe", bin_dir / "objcopy.exe"
    if not gcc.exists():
        raise SystemExit("no encuentro el gcc de SGDK en " + str(bin_dir))
    ENV["PATH"] = str(bin_dir) + os.pathsep + ENV.get("PATH", "")  # gcc busca as/ld a su lado
    out = Path(args.out)
    obj = out / "obj"
    obj.mkdir(parents=True, exist_ok=True)

    objs = []
    for src in sorted((HERE / "src").iterdir()):
        if src.suffix not in (".c", ".s"):
            continue
        o = obj / (src.stem + ".o")
        if src.suffix == ".c":
            run([gcc, *CFLAGS, "-I", HERE / "src", "-c", src, "-o", o])
        else:
            run([gcc, "-m68000", "-c", "-x", "assembler", src, "-o", o])
        objs.append(o)

    elf = out / "x2md.elf"
    libgcc = Path(args.sgdk) / "lib" / "libgcc.a"
    run([gcc, "-m68000", "-nostdlib", "-fno-use-linker-plugin", "-T", HERE / "md.ld", "-Wl,--gc-sections", "-Wl,-Map," + str(out / "x2md.map"),
         *objs, libgcc, "-o", elf])
    raw = out / "x2md.raw"
    run([objcopy, "-O", "binary", elf, raw])
    rom = bytearray(raw.read_bytes())
    raw.unlink()
    fix_checksum(rom)
    (out / "x2md.bin").write_bytes(rom)
    print("ROM: %s (%d bytes)" % (out / "x2md.bin", len(rom)))


if __name__ == "__main__":
    main()
