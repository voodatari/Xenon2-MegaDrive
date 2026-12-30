# SPDX-License-Identifier: GPL-3.0-or-later
"""Compila el banco de lógica (bench.c + núcleo Musashi) con zig cc. Salida: out/bench68k/bench.exe.

Musashi no está en el repo: se toma de ../deps-md/musashi/Musashi-master (o de X2MD_MUSASHI).
"""
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
DEPS = ROOT.parent
MUSASHI = Path(os.environ.get("X2MD_MUSASHI", DEPS / "deps-md" / "musashi" / "Musashi-master"))
ZIG = Path(os.environ.get("X2MD_ZIG", DEPS / "deps" / "zig" / "zig.exe"))
OUT = ROOT / "out" / "bench68k"

DEFS = [
    "-DM68K_EMULATE_010=0", "-DM68K_EMULATE_EC020=0", "-DM68K_EMULATE_020=0", "-DM68K_EMULATE_030=0",
    "-DM68K_EMULATE_040=0", "-DM68K_EMULATE_PMMU=0", "-DM68K_INSTRUCTION_HOOK=1", "-DM68K_SEPARATE_READS=1",
]


def run(cmd, **kw):
    r = subprocess.run([str(c) for c in cmd], **kw)
    if r.returncode:
        sys.exit("falló: " + " ".join(str(c) for c in cmd))


def main():
    gen = OUT / "gen"
    gen.mkdir(parents=True, exist_ok=True)
    make = gen / "m68kmake.exe"
    if not (gen / "m68kops.c").exists():
        run([ZIG, "cc", "-O1", "-o", make, MUSASHI / "m68kmake.c"])
        run([make, str(gen) + os.sep, MUSASHI / "m68k_in.c"])
    srcs = [HERE / "bench.c", MUSASHI / "m68kcpu.c", gen / "m68kops.c", MUSASHI / "m68kdasm.c",
            MUSASHI / "softfloat" / "softfloat.c"]
    exe = Path(sys.argv[1]) if len(sys.argv) > 1 else OUT / "bench.exe"   # otra salida si bench.exe está en uso
    run([ZIG, "cc", "-O2", "-g", "-w", "-I", MUSASHI, "-I", gen, *DEFS, "-o", exe, *srcs])
    print(exe)


if __name__ == "__main__":
    main()
