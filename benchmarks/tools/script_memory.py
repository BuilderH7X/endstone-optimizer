"""Summarize only memory counters from official BDS diagnostics captures."""

import base64
import gzip
import io
import json
import re
import statistics
import time
from pathlib import Path


COUNTERS = {
    "runtime_memory": {"used", "allocated"},
    "scripting_engine": {"Object Count", "String Count", "Property Count", "Atom Count", "Malloc Count"},
    "dynamic_properties": {"total_memory_used"},
}


def read_capture(path):
    if path.stat().st_size > 64 * 1024**2:
        raise RuntimeError("Script capture exceeds its fixture size budget")
    text = path.read_text(encoding="utf-8")
    header, end = json.JSONDecoder().raw_decode(text)
    if header.get("encoding") != "base64-gzip":
        raise RuntimeError("Unexpected BDS diagnostics encoding")
    found = {}
    for line in text[end:].strip().splitlines():
        with gzip.GzipFile(fileobj=io.BytesIO(base64.b64decode(line, validate=True))) as packet:
            decoded = packet.read(1024**2 + 1)
        if len(decoded) > 1024**2:
            raise RuntimeError("Script diagnostics frame exceeds its fixture size budget")
        for stat in json.loads(decoded)["stats"]:
            if not (allowed := COUNTERS.get(stat["name"])):
                continue
            for child in stat.get("children", ()):
                if child["name"] in allowed and child.get("values"):
                    key = f"{stat['name']}.{child['name']}"
                    found.setdefault(key, []).append(child["values"][0])
    if not {"runtime_memory.used", "runtime_memory.allocated"} <= found.keys():
        raise RuntimeError("Script memory counters were absent from the diagnostics capture")
    return {key: {"samples": len(values), "min": min(values), "median": statistics.median(values),
                  "max": max(values), "first": values[0], "last": values[-1]}
            for key, values in found.items()}


def capture_script_memory(server):
    began = time.time()
    server.request("script diagnostics startcapture", r"Diagnostics capture started")
    time.sleep(3)
    response = server.request("script diagnostics stopcapture",
                              r"Diagnostics capture stopped - saved to '([^'\r\n]+\.mcstats)'")
    path = Path(response[1]).resolve(strict=True)
    if (path.parent.name != "diagnostics" or not re.fullmatch(r"diagnostics_[\d_-]+\.mcstats", path.name)
            or path.stat().st_mtime < began - 1):
        raise RuntimeError("The BDS diagnostics path does not match the current fixture capture")
    return read_capture(path)
