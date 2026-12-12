"""Bounded, local readers for the tested Microsoft and Spark capture formats."""
from collections import defaultdict
import json
import math
import re
import struct

LIMIT = 16 * 1024 * 1024
NODES = 100_000
SAMPLES = 500_000
DEPTH = 256


def data(path):
    with path.open("rb") as stream:
        content = stream.read(LIMIT + 1)
    if len(content) > LIMIT:
        raise ValueError("Capture exceeds 16 MiB")
    return content


def json_file(path):
    try:
        return json.loads(data(path), parse_constant=lambda _: invalid("Non-finite JSON number"))
    except (RecursionError, UnicodeError) as error:
        raise ValueError("Invalid JSON encoding or nesting") from error


def invalid(message):
    raise ValueError(message)


def number(value):
    if type(value) not in (float, int) or not 0 <= value <= 1e15:
        raise ValueError("Invalid profile weight")
    return float(value)


def identifier(value):
    if type(value) is not int or not 0 <= value <= 2**31 - 1:
        raise ValueError("Invalid node identifier")
    return value


def label(value):
    if not isinstance(value, str):
        return ""
    # Keep only the basename in exports, never open a profiler-provided path.
    return value.replace("\\", "/").rsplit("/", 1)[-1][:256]


def scoped_path(value):
    if not isinstance(value, str):
        return ""
    match = re.search(r"(?:^|/)(?:behavior_packs|development_behavior_packs)/([^/]+)/", value.replace("\\", "/"))
    return match[1][:128] if match else ""


def check_children(children, size):
    if len(children) > NODES * 2 or any(not 0 <= child < size for child in children):
        raise ValueError("Invalid or oversized child references")


def graph(nodes, roots):
    """Validate a bounded tree/forest. Export parent indexes and exclusive weights."""
    parents = [-1] * len(nodes)
    depth = [0] * len(nodes)
    for index, node in enumerate(nodes):
        check_children(node["children"], len(nodes))
        for child in node["children"]:
            if parents[child] != -1 or child == index:
                raise ValueError("Repeated parent or cycle")
            parents[child] = index
    if sorted(roots) != [i for i, parent in enumerate(parents) if parent == -1]:
        raise ValueError("Invalid profile roots")
    pending = list(roots)
    order = []
    while pending:
        index = pending.pop()
        order.append(index)
        for child in nodes[index]["children"]:
            depth[child] = depth[index] + 1
            if depth[child] > DEPTH:
                raise ValueError("Profile stack exceeds depth limit")
            pending.append(child)
    if len(order) != len(nodes):
        raise ValueError("Unreachable or cyclic frames")
    return parents, order


def ranking(nodes):
    totals = defaultdict(lambda: {"self": 0.0, "inclusive": 0.0, "samples": 0})
    parents, order = graph(nodes, [i for i, n in enumerate(nodes) if n["parent"] == -1])
    for index in order:
        node = nodes[index]
        key = tuple(node[name] for name in ("module", "name", "confidence", "location", "pack_folder"))
        row = totals[key]
        row["self"] += node["self"]
        row["samples"] = (row["samples"] + node["samples"]) if node["samples"] is not None else None
        parent = parents[index]
        while parent != -1:
            ancestor = nodes[parent]
            if all(ancestor[name] == value for name, value in zip(
                    ("module", "name", "confidence", "location", "pack_folder"), key)):
                break
            parent = parents[parent]
        if parent == -1:
            row["inclusive"] += node["inclusive"]
    total = sum(n["self"] for n in nodes)
    return sorted((dict(zip(("module", "name", "confidence", "location", "pack_folder"), key),
                        **row, self_share=row["self"] / total if total else None)
                   for key, row in totals.items()), key=lambda row: -row["self"])


def script(path):
    capture = json_file(path)
    if not isinstance(capture, dict):
        raise ValueError("Unsupported CPU profile root")
    raw, refs, deltas = (capture.get(field) for field in ("nodes", "samples", "timeDeltas"))
    if not all(isinstance(value, list) for value in (raw, refs, deltas)):
        raise ValueError("Expected sampled Microsoft CPU profile")
    if not 1 <= len(raw) <= NODES or len(refs) != len(deltas) or len(refs) > SAMPLES:
        raise ValueError("Inconsistent or oversized CPU profile")
    index = {}
    for row in raw:
        if not isinstance(row, dict):
            raise ValueError("Malformed profile node")
        node_id = identifier(row.get("id"))
        if node_id in index:
            raise ValueError("Duplicate profile node")
        index[node_id] = len(index)
    nodes = []
    for row in raw:
        frame = row.get("callFrame")
        children = row.get("children", [])
        if not isinstance(frame, dict) or not isinstance(children, list) or len(children) > NODES:
            raise ValueError("Malformed call frame")
        mapped = [index.get(identifier(ref), -1) for ref in children]
        url = frame.get("url", "")
        function = str(frame.get("functionName") or "(anonymous)")[:256]
        native = "::" in function
        lineno = frame.get("lineNumber")
        nodes.append({"module": "Native Script API" if native else "Script",
                      "name": function, "confidence": "profiler_label", "location":
                      label(url) + (f":{lineno + 1}" if type(lineno) is int and 0 <= lineno < 1e8 else ""),
                      "pack_folder": scoped_path(url), "children": mapped, "samples": 0,
                      "self": 0.0, "inclusive": 0.0})
    referenced = {child for node in nodes for child in node["children"]}
    roots = [i for i in range(len(nodes)) if i not in referenced]
    parents, order = graph(nodes, roots)
    dropped = 0
    for ref, delta in zip(refs, deltas):
        weight = number(delta)
        target = index.get(identifier(ref))
        if target is None:
            dropped += 1
            continue
        nodes[target]["samples"] += 1
        nodes[target]["self"] += weight
    for i in reversed(order):
        node = nodes[i]
        node["parent"] = parents[i]
        node["inclusive"] = node["self"] + sum(nodes[j]["inclusive"] for j in node["children"])
    start, end = capture.get("startTime"), capture.get("endTime")
    duration = ((end - start) / 1e6 if type(start) is int and type(end) is int and 0 <= start <= end < 2**63 else None)
    return {"kind": "script", "format": "Microsoft sampled CPU JSON", "unit": "delta_us",
            "sample_count": len(refs) - dropped, "invalid_references": dropped, "duration_s": duration,
            "start_utc_ms": start / 1000 if type(start) is int and 10**15 <= start < 10**16 else None,
            "threads": [{"name": "Script CPU profile", "nodes": nodes, "hotspots": ranking(nodes)}]}


def varint(data, pos):
    value = 0
    for shift in range(0, 70, 7):
        if pos >= len(data):
            raise ValueError("Truncated Spark varint")
        byte = data[pos]
        pos += 1
        if shift == 63 and byte > 1:
            raise ValueError("Overflowing Spark varint")
        value |= (byte & 127) << shift
        if not byte & 128:
            return value, pos
    raise ValueError("Invalid Spark varint")


def fields(data):
    pos = count = 0
    while pos < len(data):
        count += 1
        if count > 300_000:
            raise ValueError("Too many fields in Spark message")
        key, pos = varint(data, pos)
        field, wire = key >> 3, key & 7
        if field == 0:
            raise ValueError("Invalid protobuf field")
        if wire == 0:
            value, pos = varint(data, pos)
        else:
            if wire == 2:
                size, pos = varint(data, pos)
            elif wire in (1, 5):
                size = 8 if wire == 1 else 4
            else:
                raise ValueError("Unsupported Spark wire encoding")
            end = pos + size
            if end > len(data):
                raise ValueError("Truncated Spark field")
            value, pos = data[pos:end], end
        yield field, wire, value


def count_refs(items, index):
    result = []
    for field, wire, value in items:
        if field != index:
            continue
        if wire == 0:
            result.append(value)
        elif wire == 2:
            pos = 0
            while pos < len(value):
                ref, pos = varint(value, pos)
                result.append(ref)
                if len(result) > NODES:
                    raise ValueError("Too many Spark references")
        else:
            raise ValueError("Invalid Spark child encoding")
    return result


def weight(items, index):
    total = 0
    for field, wire, value in items:
        if field == index:
            if wire not in (1, 2) or len(value) % 8:
                raise ValueError("Invalid Spark weight encoding")
            total += sum(number(part[0]) for part in struct.iter_unpack("<d", value))
    return total


def scalar(items, index, wire, default=None):
    return next((value for key, kind, value in items if key == index and kind == wire), default)


def text(items, index):
    return bytes(scalar(items, index, 2, b"")[:512]).decode("utf-8", errors="replace")


def spark(path):
    blob = memoryview(data(path))
    root = list(fields(blob))
    metadata = scalar(root, 1, 2)
    if metadata is None:
        raise ValueError("Unsupported Spark sampler envelope")
    meta = list(fields(metadata))
    mode = scalar(meta, 15, 0, 0)
    if mode not in (0, 1):
        raise ValueError("Unsupported Spark sampler mode")
    threads = []
    remaining = NODES
    for _, _, payload in (field for field in root if field[:2] == (2, 2)):
        if len(threads) == 128:
            raise ValueError("Too many Spark thread roots")
        root_items = list(fields(payload))
        spans = [list(fields(item)) for key, wire, item in root_items if (key, wire) == (3, 2)]
        remaining -= len(spans)
        if remaining < 0:
            raise ValueError("Too many Spark frames")
        nodes = []
        for frame in spans:
            method = text(frame, 4)
            confidence = "profiler_resolved"
            address = re.match(r"^0x[0-9a-f]+", method, re.IGNORECASE)
            if address:
                confidence = "tentative" if "(" in method else "unresolved"
            nodes.append({"module": label(text(frame, 3)), "name": method or "(unknown)",
                          "confidence": confidence, "address": address[0] if address else None,
                          "location": "", "pack_folder": "", "children": count_refs(frame, 9),
                          "inclusive": weight(frame, 8), "samples": None})
        if not nodes:
            continue
        parents, order = graph(nodes, count_refs(root_items, 5))
        for i in order:
            node = nodes[i]
            node["parent"] = parents[i]
            residual = node["inclusive"] - sum(nodes[j]["inclusive"] for j in node["children"])
            if residual < -max(1e-6, node["inclusive"] * 1e-8):
                raise ValueError("Inconsistent Spark parent and child weights")
            node["self"] = max(0, residual)
        threads.append({"name": text(root_items, 1), "nodes": nodes, "hotspots": ranking(nodes),
                        "root_weight": weight(root_items, 4)})
    if not threads:
        raise ValueError("Spark capture has no supported stack trees")
    begin = scalar(meta, 2, 0)
    end = scalar(meta, 11, 0)
    return {"kind": "allocation" if mode else "native", "format": "Spark SamplerData, 0.6.3 tested",
            "unit": "sampled_bytes" if mode else "weighted_ms", "sample_count": None,
            "recorded_tick_count": scalar(meta, 12, 0), "interval": scalar(meta, 3, 0),
            "duration_s": (end - begin) / 1000 if begin is not None and end is not None and end >= begin else None,
            "start_utc_ms": begin, "end_utc_ms": end, "threads": threads}


def parse(path):
    if path.suffix.lower() == ".cpuprofile":
        return script(path)
    if path.suffix.lower() == ".sparkprofile":
        return spark(path)
    raise ValueError("Unsupported profile extension")
