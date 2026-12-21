"""Export sampled timing and module weights without addresses or raw symbols."""

import argparse
from collections import defaultdict
import json
from pathlib import Path
import re

from profiles import parse


WAIT_FRAME = re.compile(r"^(?:Nt|Zw)(?:DelayExecution|WaitFor(?:SingleObject|MultipleObjects|AlertByThreadId))$")
WAIT_MODULES = {"ntdll.dll"}


def module_group(name):
    name = name.lower()
    if name in ("bedrock_server", "bedrock_server.exe"):
        return "bedrock"
    if "spark" in name or "endstone" in name:
        return "instrumentation_or_loader"
    if not name or name == "unknown":
        return "unresolved_module"
    return "other_module"


def summarize(path):
    capture = parse(path)
    threads = defaultdict(lambda: {"stack_roots": 0, "exclusive_weight": defaultdict(float),
                                   "frame_evidence_weight": defaultdict(float)})
    for thread in capture["threads"]:
        thread_name = thread["name"].split(" (#", 1)[0].strip().lower()
        group = "server_thread" if thread_name in ("server thread", "mc_server") else "other_threads"
        counts = threads[group]
        counts["stack_roots"] += 1
        for row in thread["hotspots"]:
            counts["exclusive_weight"][module_group(row["module"])] += row["self"]
            if capture["kind"] == "allocation":
                evidence = "allocation_sample"
            elif row["module"].lower() in WAIT_MODULES and WAIT_FRAME.fullmatch(row["name"]):
                evidence = "known_wait_leaf"
            elif row["confidence"] == "unresolved":
                evidence = "unresolved_leaf"
            else:
                evidence = "other_leaf"
            counts["frame_evidence_weight"][evidence] += row["self"]
    return {"unit": capture["unit"], "capture_kind": capture["kind"], "threads": threads}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", type=Path)
    args = parser.parse_args()
    print(json.dumps(summarize(args.profile), indent=2))
