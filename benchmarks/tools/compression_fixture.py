"""Offline raw-DEFLATE comparison. Does not open sockets or use captured traffic."""
import argparse
import ctypes as c
import json
from pathlib import Path
import random
import statistics
import time
import zlib


def load_deflate(path):
    lib = c.CDLL(str(path.resolve(strict=True)))
    for name, args, result in (
        ("alloc_compressor", [c.c_int], c.c_void_p),
        ("alloc_decompressor", [], c.c_void_p),
        ("free_compressor", [c.c_void_p], None),
        ("free_decompressor", [c.c_void_p], None),
        ("deflate_compress_bound", [c.c_void_p, c.c_size_t], c.c_size_t),
        ("deflate_compress", [c.c_void_p, c.c_char_p, c.c_size_t, c.c_void_p, c.c_size_t], c.c_size_t),
        ("deflate_decompress", [c.c_void_p, c.c_char_p, c.c_size_t, c.c_void_p, c.c_size_t,
                               c.POINTER(c.c_size_t)], c.c_int),
    ):
        fn = getattr(lib, "libdeflate_" + name)
        fn.argtypes, fn.restype = args, result
    return lib


def zlib_encode(data):
    stream = zlib.compressobj(6, zlib.DEFLATED, -15)
    return stream.compress(data) + stream.flush()


def measure(operation, value, repetitions):
    cpu = time.process_time_ns()
    start = time.perf_counter_ns()
    for _ in range(repetitions):
        result = operation(value)
    scale = 1000 * repetitions
    return result, (time.perf_counter_ns() - start) / scale, (time.process_time_ns() - cpu) / scale


def compare(lib, compressor, decompressor, data):
    bound = lib.libdeflate_deflate_compress_bound(compressor, len(data))
    encoded_buffer = c.create_string_buffer(bound)
    decoded_buffer = c.create_string_buffer(max(1, len(data)))
    actual = c.c_size_t()

    def encode_with(context, value):
        count = lib.libdeflate_deflate_compress(context, value, len(value), encoded_buffer, bound)
        if count == 0:
            raise ValueError("Compression returned no output")
        return encoded_buffer[:count]

    def fresh_context(value):
        context = lib.libdeflate_alloc_compressor(6)
        if not context:
            raise MemoryError("Failed to allocate compressor")
        try:
            return encode_with(context, value)
        finally:
            lib.libdeflate_free_compressor(context)

    def decode(value):
        result = lib.libdeflate_deflate_decompress(decompressor, value, len(value),
                                                   decoded_buffer, len(data), c.byref(actual))
        if result != 0 or actual.value != len(data):
            raise ValueError("Unexpected decompression result or size")
        return decoded_buffer[:actual.value]

    loops = max(8, min(512, 4 * 1024**2 // max(1, len(data))))
    treatments = (
        ("zlib", zlib_encode, lambda value: zlib.decompress(value, -15)),
        ("libdeflate-fresh", fresh_context, decode),
        ("libdeflate-reused", lambda value: encode_with(compressor, value), decode),
    )
    trials = {name: [] for name, _, _ in treatments}
    for pair in range(5):
        for name, encode, decompress in treatments if pair % 2 == 0 else reversed(treatments):
            encoded, wall_encode, cpu_encode = measure(encode, data, loops)
            decoded, wall_decode, cpu_decode = measure(decompress, encoded, loops)
            if decoded != data or zlib.decompress(encoded, -15) != data or decode(encoded) != data:
                raise ValueError("Lossless cross-decoder parity failure")
            if len(encoded) > 2:
                try:
                    decode(encoded[:len(encoded) // 2])
                except ValueError:
                    pass
                else:
                    raise ValueError("Truncated fixture was accepted")
            trials[name].append({"bytes": len(encoded), "encode_us": wall_encode, "encode_cpu_us": cpu_encode,
                                 "decode_us": wall_decode, "decode_cpu_us": cpu_decode})
    return {name: {key: statistics.median(trial[key] for trial in runs) for key in runs[0]}
            for name, runs in trials.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("libdeflate", type=Path)
    args = parser.parse_args()
    lib = load_deflate(args.libdeflate)
    comp = lib.libdeflate_alloc_compressor(6)
    decomp = lib.libdeflate_alloc_decompressor()
    if not comp or not decomp:
        raise MemoryError("Failed to initialize compression fixture")
    print(json.dumps({"zlib": zlib.ZLIB_RUNTIME_VERSION, "libdeflate": args.libdeflate.name}), flush=True)
    try:
        for size_kib in (0, 1, 4, 16, 64, 256, 1024):
            noise = random.Random(708).randbytes(size_kib * 1024)
            structured = b"".join(b"region=64:64\x00block=stone\x00" + noise[i:i+8]
                                  for i in range(0, len(noise), 32))[:len(noise)]
            structured = structured.ljust(len(noise), b"\x00")
            for kind, payload in (("structured", structured), ("noise", noise)) if size_kib else (("empty", b""),):
                print(json.dumps({"size_kib": size_kib, "fixture": kind,
                                  "medians": compare(lib, comp, decomp, payload)}), flush=True)
    finally:
        lib.libdeflate_free_compressor(comp)
        lib.libdeflate_free_decompressor(decomp)


if __name__ == "__main__":
    main()
