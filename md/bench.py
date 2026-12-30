#!/usr/bin/env python3
"""Banco de pruebas: arranca la ROM en BlastEm (una ventana) y la controla con el gdb de SGDK por su puerto remoto.

uso: python -I md/bench.py [--region U|E] [--frames N] [--print EXPR ...] [--trace-x0 N]

- Para en el vblank número N y escribe el valor de cada expresión (símbolos del ELF, p. ej. dbg_steps).
- --trace-x0 N: además, en los N vblanks siguientes, escribe dbg_x0 (posición mostrada del objeto 0) y acc,
  para comprobar que la interpolación da una posición nueva en cada imagen.
Cierra BlastEm al acabar (solo el proceso que ha abierto).
"""
import argparse
import os
import socket
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DEPS = ROOT.parent / "deps-md"
BLASTEM = DEPS / "blastem" / "blastem-win64-1.0.0" / "blastem.exe"
GDB = DEPS / "sgdk" / "bin" / "gdb.exe"


def wait_port(port, timeout=15):
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            socket.create_connection(("127.0.0.1", port), 0.5).close()
            return True
        except OSError:
            time.sleep(0.2)
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", default=str(ROOT / "out" / "x2md.bin"))
    ap.add_argument("--elf", default=str(ROOT / "out" / "x2md.elf"))
    ap.add_argument("--region", default="U", choices=["U", "E", "J"])
    ap.add_argument("--frames", type=int, default=300)
    ap.add_argument("--print", nargs="*", default=["dbg_vblanks", "dbg_steps", "dbg_holds", "dbg_moves"])
    ap.add_argument("--trace-x0", type=int, default=0)
    ap.add_argument("--brk", default="vblank", help="función en la que parar (cuenta las veces)")
    args = ap.parse_args()

    emu = subprocess.Popen([str(BLASTEM), "-r", args.region, args.rom, "-D"], cwd=str(BLASTEM.parent),
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        # BlastEm abre el puerto 1234 y espera; no hay que conectar antes para comprobarlo (aceptaría esa conexión).
        time.sleep(2.0)
        cmds = ["set pagination off", "set confirm off", "target remote :1234", "break " + args.brk,
                "ignore 1 %d" % max(args.frames - 1, 0), "continue"]
        cmds += ["printf \"%s = %%d\\n\", %s" % (e, e) for e in args.print]
        for _ in range(args.trace_x0):
            cmds += ["continue", "printf \"x0 %d acc %d\\n\", dbg_x0, acc"]
        cmds += ["kill"]
        gdb_args = [str(GDB), "-batch", "-nx"]
        for c in cmds:
            gdb_args += ["-ex", c]
        gdb_args.append(args.elf)
        r = subprocess.run(gdb_args, capture_output=True, text=True, timeout=120)
        lines = [l for l in r.stdout.splitlines() if " = " in l or l.startswith("x0 ")]
        print("\n".join(lines) if lines else r.stdout + r.stderr)
    finally:
        emu.kill()
        emu.wait()


if __name__ == "__main__":
    sys.exit(main())
