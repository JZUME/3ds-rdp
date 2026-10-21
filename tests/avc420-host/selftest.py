#!/usr/bin/env python3
"""Self-test of the AVC420 spike tools (T16) on a synthetic stream.

Encodes a test pattern with libx264 at 1000 x 600 (coded 1008 x 608, so the
SPS crops), wraps each access unit in an AVC420 metablock as a capture would
record it, then checks that scripts/avc420-extract.py finds the size and
every access unit, that avc420-ref decodes all of them with no delay, and
that scripts/avc420-compare.py recognises a picture set converted from the
reference (exact) and the same set shown one update late.

This checks the tools, not MVD and not what Windows sends: a test pattern
from libx264 is not RDP evidence. Needs the ffmpeg command with libx264.
"""

import base64
import importlib.util
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(HERE, "selftest.out")
WIDTH, HEIGHT = 1000, 600
CODED_W, CODED_H = 1008, 608
FRAMES = 61


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), os.path.join(ROOT, "scripts", name + ".py"))
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def check(condition, message):
    if not condition:
        print(f"FAIL: {message}")
        sys.exit(1)
    print(f"ok: {message}")


def main():
    extract = load("avc420-extract")
    compare = load("avc420-compare")
    shutil.rmtree(OUT, ignore_errors=True)
    capture = os.path.join(OUT, "capture")
    os.makedirs(capture)

    # No B-frames and an access unit delimiter before each picture, like a
    # low-latency RDP encoder (the delimiters only make splitting easy here).
    h264 = os.path.join(OUT, "pattern.h264")
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                    f"testsrc2=size={WIDTH}x{HEIGHT}:rate=30", "-frames:v", str(FRAMES),
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-tune", "zerolatency", "-bf", "0",
                    "-g", "40", "-x264-params", "aud=1", h264], check=True)
    with open(h264, "rb") as handle:
        stream = handle.read()
    units, current = [], b""
    for nal in extract.split_nals(stream):
        if nal and (nal[0] & 0x1F) == 9 and current:
            units.append(current)
            current = b""
        current += b"\x00\x00\x00\x01" + nal
    units.append(current)
    check(len(units) == FRAMES, f"{FRAMES} access units in the test stream ({len(units)})")

    # One region rectangle over the whole picture, QP 22, quality 100.
    metablock = (1).to_bytes(4, "little") + b"".join(v.to_bytes(2, "little") for v in (0, 0, WIDTH, HEIGHT))
    metablock += bytes([22, 100])
    for i, unit in enumerate(units):
        with open(os.path.join(capture, f"{i:08x}.raw"), "w", encoding="ascii") as handle:
            for key, value in (("frameid", i), ("surfaceId", 1), ("codecId", 11), ("left", 0), ("top", 0),
                               ("right", WIDTH), ("bottom", HEIGHT), ("t_us", i * 33333), ("decode_us", 0),
                               ("status", 0)):
                handle.write(f"{key}: {value}\n")
            handle.write("data: " + base64.b64encode(metablock + unit).decode() + "\n")

    report = subprocess.run([sys.executable, os.path.join(ROOT, "scripts", "avc420-extract.py"), "--out", OUT,
                             "--name", "pattern", capture], check=True, capture_output=True, text=True).stdout
    print(report)
    check(f"coded {CODED_W}x{CODED_H}, shown {WIDTH}x{HEIGHT}" in report, "the SPS size and crop are read")
    stem = os.path.join(OUT, "pattern-0")
    with open(stem + ".idx", encoding="ascii") as handle:
        lines = handle.read().splitlines()
    check(lines[1] == f"size {CODED_W} {CODED_H} {WIDTH} {HEIGHT}", "the .idx has the size line")
    check(sum(1 for line in lines if line.startswith("au ")) == FRAMES, "the .idx has every access unit")
    with open(stem + ".h264", "rb") as handle:
        check(handle.read() == b"".join(units), "the .h264 is the access units without their metablocks")

    ref = subprocess.run([os.path.join(HERE, "avc420-ref"), stem], capture_output=True, text=True)
    print(ref.stdout)
    check(ref.returncode == 0, "avc420-ref decodes every access unit")
    check("0 access unit(s) gave no picture at once" in ref.stdout, "every access unit gives its picture at once")

    # Stand-ins for MVD's output: the reference converted the way MVD might.
    i420 = CODED_W * CODED_H * 3 // 2
    full = (CODED_W, CODED_H)
    matrix = compare.MATRICES["BT.601 limited"]
    for name, source in (("exact", ".ref.yuv"), ("late", ".ref-prev.yuv")):
        with open(stem + f".{name}.rgb565", "wb") as out:
            for frame in compare.frames(stem + source, i420):
                for r, g, b in compare.i420_to_565(frame, CODED_W, CODED_H, matrix, full, 1):
                    out.write(((r << 11) | (g << 5) | b).to_bytes(2, "little"))
    exact = subprocess.run([sys.executable, os.path.join(ROOT, "scripts", "avc420-compare.py"), stem, "--mvd",
                            stem + ".exact.rgb565"], check=True, capture_output=True, text=True).stdout
    print(exact)
    check("fits BT.601 limited, RGB565" in exact, "the comparison finds the conversion")
    check("worst inf dB; 0 of 3" in exact, "a picture set converted from the reference matches exactly")
    check("against BT.709 full, the conversion FreeRDP" in exact, "a conversion other than FreeRDP's is measured against it")
    late = subprocess.run([sys.executable, os.path.join(ROOT, "scripts", "avc420-compare.py"), stem, "--mvd",
                           stem + ".late.rgb565"], check=True, capture_output=True, text=True).stdout
    print(late)
    check("2 of 3 picture(s) match the update before" in late, "pictures one update late are flagged")
    print("all passed")


if __name__ == "__main__":
    main()
