"""Summarize file syscall observations without exporting traced paths."""

import re
from collections import Counter, defaultdict

CALL = re.compile(r"^(\d+\.\d+) (\w+)\((.*)\)\s+= (-?\d+).* <(\d+\.\d+)>$")
PATH = re.compile(r'"((?:[^"\\]|\\.)*)"')
DIRECTORY = re.compile(r"<(/[^>]+)>")
PATH_CAP = 20000


def category(value):
    value = "/" + value.replace("\\", "/").lstrip("./").lower()
    if "/worlds/" in value:
        return "world"
    if "/behavior_packs/" in value or "/resource_packs/" in value:
        return "pack"
    if "/plugins/" in value or "/.endstone" in value:
        return "plugin"
    if "/site-packages/" in value or "/lib/" in value or ".so" in value:
        return "library"
    if "/server.properties" in value or "/endstone.toml" in value:
        return "configuration"
    return "other"


def summarize(paths, start, banner, ready):
    counts = defaultdict(Counter)
    opened = Counter()
    overflow = 0
    unmatched = 0
    for path in paths:
        with path.open(encoding="utf-8", errors="replace") as trace:
            for line in trace:
                match = CALL.match(line.rstrip())
                if not match:
                    if re.match(r"^\d+\.\d+ \w+\(", line):
                        unmatched += 1
                    continue
                epoch, syscall, arguments, result, elapsed = match.groups()
                epoch, elapsed = float(epoch), float(elapsed)
                if epoch < start or epoch + elapsed > ready:
                    continue
                phase = "before_bds_banner" if banner is not None and epoch < banner else "after_bds_banner"
                pathname = PATH.search(arguments)
                directory = DIRECTORY.search(arguments)
                value = pathname[1] if pathname else ""
                if directory and not value.startswith("/"):
                    value = directory[1] + "/" + value
                group = counts[(phase, category(value), syscall)]
                group["calls"] += 1
                group["failed"] += int(result) < 0
                group["summed_us"] += round(elapsed * 1000000)
                if syscall in ("openat", "openat2") and value and int(result) >= 0:
                    if value in opened or len(opened) < PATH_CAP:
                        opened[value] += 1
                    else:
                        overflow += 1
    return {
        "groups": [{"phase": phase, "category": kind, "syscall": syscall, **row}
                   for (phase, kind, syscall), row in sorted(counts.items())],
        "distinct_open_arguments": len(opened),
        "repeated_successful_opens": sum(count - 1 for count in opened.values()),
        "open_argument_overflow": overflow,
        "unparsed_call_lines": unmatched,
    }
