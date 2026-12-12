"""Verify semantic and byte parity after masking the two measured timing values."""
import json
import re
import sys
from pathlib import Path

TIMING = rb'("report_prepare(?:_and_first_writes)?_ms": )[^,\n]+'
if __name__ == "__main__":
    baseline, candidate = map(Path, sys.argv[1:])
    for name in ("samples.csv", "summary.md", "report.json"):
        left, right = ((folder / name).read_bytes() for folder in (baseline, candidate))
        if name.endswith(".json"):
            for data in (left, right):
                values = json.loads(data)
                if not all(isinstance(values[key], (float, int)) and values[key] >= 0
                           for key in ("report_prepare_ms", "report_prepare_and_first_writes_ms")):
                    raise ValueError("Missing or invalid timing")
            left, right = (re.sub(TIMING, rb"\g<1>0", data) for data in (left, right))
        if left != right:
            raise ValueError(f"Report bytes differ for {name}")
