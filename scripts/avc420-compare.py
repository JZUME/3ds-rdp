#!/usr/bin/env python3
"""Compare the New 3DS decoder's pictures with the desktop reference (T16).

tests/mvd-3ds saves the RGB565 picture MVD rendered after the first access
unit of a stream and after every 30th (<stem>.mvd.rgb565); the reference
decoder in tests/avc420-host saves the same pictures as I420
(<stem>.ref.yuv), and the picture before each (<stem>.ref-prev.yuv). This
converts the reference to RGB565 the ways MVD might (BT.601 or BT.709,
limited or full range; RGB or BGR channel order), keeps the one that fits
the first picture best, and gives the PSNR of every picture against the
reference at the same access unit and at the one before, over the part of
the picture the SPS says is shown. A picture that matches the one before
better than its own means MVD shows each update one late. When MVD's
conversion is not BT.709 full range, which is what FreeRDP applies to AVC420
(libfreerdp/primitives/prim_internal.h, YUV2R), it also gives the PSNR
against that: how far MVD's colours are from what an RDP client shows.

  scripts/avc420-compare.py STEM [--mvd FILE]

PSNR is over 8-bit RGB after both sides are reduced to RGB565, so a perfect
match is "inf". Standard library only; slow, but a capture has few pictures.
"""

from __future__ import annotations

import argparse
import math
import sys

MATRICES = {
    # name: (limited range, Kr V->R, Kgu U->G, Kgv V->G, Kb U->B)
    "BT.601 limited": (True, 1.596, 0.392, 0.813, 2.017),
    "BT.709 limited": (True, 1.793, 0.213, 0.533, 2.112),
    "BT.601 full": (False, 1.402, 0.344, 0.714, 1.772),
    "BT.709 full": (False, 1.5748, 0.1873, 0.4681, 1.8556),
}


# What FreeRDP converts AVC420 with: 403, 48, 120 and 475 over 256.
RDP_MATRIX = "BT.709 full"


def read_size(stem: str) -> tuple[int, int, int, int]:
    with open(stem + ".idx", encoding="ascii") as handle:
        for line in handle:
            parts = line.split()
            if parts and parts[0] == "size":
                return tuple(int(p) for p in parts[1:5])
    raise SystemExit(f"{stem}.idx has no size line")


def clamp(value: float) -> int:
    return 0 if value < 0 else 255 if value > 255 else int(value + 0.5)


def i420_to_565(frame: bytes, width: int, height: int, matrix: tuple, crop: tuple, step: int) -> list:
    """RGB565 (as (r5, g6, b5) tuples) of the shown area, every step-th pixel."""
    limited, kr, kgu, kgv, kb = matrix
    cw = (width + 1) // 2
    u_base = width * height
    v_base = u_base + cw * ((height + 1) // 2)
    out = []
    for y in range(0, crop[1], step):
        row = y * width
        crow = (y // 2) * cw
        for x in range(0, crop[0], step):
            luma = frame[row + x]
            u = frame[u_base + crow + x // 2] - 128
            v = frame[v_base + crow + x // 2] - 128
            if limited:
                luma = 1.164 * (luma - 16)
            r = clamp(luma + kr * v)
            g = clamp(luma - kgu * u - kgv * v)
            b = clamp(luma + kb * u)
            out.append((r >> 3, g >> 2, b >> 3))
    return out


def rgb565_pixels(frame: bytes, width: int, crop: tuple, step: int, bgr: bool) -> list:
    out = []
    for y in range(0, crop[1], step):
        row = y * width
        for x in range(0, crop[0], step):
            o = 2 * (row + x)
            value = frame[o] | (frame[o + 1] << 8)
            hi, mid, lo = value >> 11, (value >> 5) & 0x3F, value & 0x1F
            out.append((lo, mid, hi) if bgr else (hi, mid, lo))
    return out


def psnr(a: list, b: list) -> float:
    total = 0
    for (r1, g1, b1), (r2, g2, b2) in zip(a, b):
        # Back to 8 bits per channel, as a screen shows them.
        dr = (r1 - r2) * 255 / 31
        dg = (g1 - g2) * 255 / 63
        db = (b1 - b2) * 255 / 31
        total += dr * dr + dg * dg + db * db
    mse = total / (3 * len(a))
    return math.inf if mse == 0 else 10 * math.log10(255 * 255 / mse)


def frames(path: str, size: int) -> list:
    with open(path, "rb") as handle:
        data = handle.read()
    return [data[i:i + size] for i in range(0, len(data) - size + 1, size)]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("stem", help="the stream, as for the .idx and .h264 files")
    parser.add_argument("--mvd", help="MVD pictures (default STEM.mvd.rgb565)")
    args = parser.parse_args()

    width, height, crop_w, crop_h = read_size(args.stem)
    crop = (crop_w, crop_h)
    i420 = width * height + 2 * ((width + 1) // 2) * ((height + 1) // 2)
    ref = frames(args.stem + ".ref.yuv", i420)
    prev = frames(args.stem + ".ref-prev.yuv", i420)
    mvd = frames(args.mvd or args.stem + ".mvd.rgb565", width * height * 2)
    count = min(len(ref), len(prev), len(mvd))
    if count == 0:
        print("no pictures to compare")
        return 1
    if len(ref) != len(mvd):
        print(f"note: {len(mvd)} MVD picture(s), {len(ref)} reference picture(s); comparing {count}")

    # Pick the conversion on the first picture that is not flat (a black
    # desktop fits every matrix), on a coarse grid.
    probe = next((k for k in range(count) if len(set(ref[k][: width * height: 97])) > 4), 0)
    best = None
    for name, matrix in MATRICES.items():
        reference = i420_to_565(ref[probe], width, height, matrix, crop, 4)
        for bgr in (False, True):
            score = psnr(reference, rgb565_pixels(mvd[probe], width, crop, 4, bgr))
            if best is None or score > best[0]:
                best = (score, name, bgr)
    _, name, bgr = best
    print(f"{args.stem}: coded {width}x{height}, shown {crop_w}x{crop_h}; "
          f"MVD output fits {name}, {'BGR' if bgr else 'RGB'}565 best (picture {probe})")

    late = 0
    worst = math.inf
    worst_rdp = math.inf
    for k in range(count):
        shown = rgb565_pixels(mvd[k], width, crop, 1, bgr)
        same = psnr(i420_to_565(ref[k], width, height, MATRICES[name], crop, 1), shown)
        before = psnr(i420_to_565(prev[k], width, height, MATRICES[name], crop, 1), shown)
        flag = ""
        if before > same:
            late += 1
            flag = "  <- matches the picture before"
        worst = min(worst, same)
        rdp = ""
        if name != RDP_MATRIX:
            score = psnr(i420_to_565(ref[k], width, height, MATRICES[RDP_MATRIX], crop, 1), shown)
            worst_rdp = min(worst_rdp, score)
            rdp = f", {score:.2f} dB against FreeRDP's colours"
        print(f"  access unit {30 * k}: PSNR {same:.2f} dB against its own picture, "
              f"{before:.2f} dB against the one before{rdp}{flag}")
    print(f"  worst {worst:.2f} dB; {late} of {count} picture(s) match the update before better than their own")
    if name != RDP_MATRIX:
        print(f"  worst {worst_rdp:.2f} dB against {RDP_MATRIX}, the conversion FreeRDP shows AVC420 with")
    return 0


if __name__ == "__main__":
    sys.exit(main())
