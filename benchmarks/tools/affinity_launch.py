"""Set Windows launcher affinity before Endstone starts its BDS child."""

import runpy
import sys

import psutil


if __name__ == "__main__":
    cpus = [int(value) for value in sys.argv[1].split(",")]
    launcher = psutil.Process()
    launcher.cpu_affinity(cpus)
    if sorted(launcher.cpu_affinity()) != cpus:
        raise RuntimeError("Windows did not apply the requested launcher affinity")
    sys.argv = ["endstone", *sys.argv[2:]]
    runpy.run_module("endstone", run_name="__main__", alter_sys=True)
