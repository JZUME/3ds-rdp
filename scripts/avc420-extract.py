#!/usr/bin/env python3
"""Split captured RDP AVC420 updates into H.264 streams and report on them (T16).

Reads the surface commands tests/avc420-host/avc420-capture records (one
<n>.raw file a command; FreeRDP's own GFX frame dump, WITH_GFX_FRAME_DUMP,
writes the same format without the timings), keeps the AVC420 ones (codec
0x000B, RDPGFX_AVC420_BITMAP_STREAM in MS-RDPEGFX 2.2.4.4), strips the H.264
metablock from each and writes, for every surface and every run of updates
with one sequence parameter set:

  <out>/<name>-<n>.h264  the access units as received, an Annex B stream
  <out>/<name>-<n>.idx   one line per access unit, for tests/mvd-3ds and
                         tests/avc420-host (format below)

Then it prints what the stream is made of: profile, level, size, reference
frames, entropy coding, IDR spacing, slices, access unit sizes, the region
rectangles and QPs the host sent, and how far apart the updates came.

The .idx format, one record a line, fields separated by single spaces:

  avc420 1                                  version
  size <coded w> <coded h> <crop w> <crop h> from the SPS
  au <offset> <length> <idr> <frame id> <left> <top> <right> <bottom> <rects> <t_us>

offset and length are bytes in the .h264 file; left..bottom is the surface
command's destination rectangle; t_us is microseconds since the first update
reached the client's GDI (from the capture client; for a plain FreeRDP dump,
from the files' modification times, which is only a bound).

Standard library only. Usage:

  scripts/avc420-extract.py [--out DIR] [--name NAME] CAPTURE_DIR
"""

from __future__ import annotations

import argparse
import base64
import os
import statistics
import sys
from dataclasses import dataclass, field

# RDPGFX_CODECID_* in MS-RDPEGFX 2.2.4.4.
CODEC_NAMES = {
    0x0000: "uncompressed",
    0x0003: "CAVIDEO (RemoteFX)",
    0x0008: "ClearCodec",
    0x0009: "progressive",
    0x000A: "planar",
    0x000B: "AVC420",
    0x000C: "alpha",
    0x000E: "AVC444",
    0x000F: "AVC444v2",
}
CODEC_AVC420 = 0x000B
CODEC_AVC444 = (0x000E, 0x000F)

NAL_NAMES = {
    1: "non-IDR slice",
    5: "IDR slice",
    6: "SEI",
    7: "SPS",
    8: "PPS",
    9: "access unit delimiter",
    12: "filler",
}
SLICE_TYPES = {0: "P", 1: "B", 2: "I", 3: "SP", 4: "SI"}
PROFILES = {
    66: "Baseline",
    77: "Main",
    88: "Extended",
    100: "High",
    110: "High 10",
    122: "High 4:2:2",
    244: "High 4:4:4",
}


class BitReader:
    """Exp-Golomb reader over an RBSP (emulation prevention bytes removed)."""

    def __init__(self, data: bytes):
        self.data = data
        self.pos = 0

    def u(self, n: int) -> int:
        value = 0
        for _ in range(n):
            byte = self.data[self.pos >> 3] if (self.pos >> 3) < len(self.data) else 0
            value = (value << 1) | ((byte >> (7 - (self.pos & 7))) & 1)
            self.pos += 1
        return value

    def ue(self) -> int:
        zeros = 0
        while self.u(1) == 0:
            zeros += 1
            if zeros > 31:
                raise ValueError("bad exp-Golomb code")
        return (1 << zeros) - 1 + self.u(zeros)

    def se(self) -> int:
        k = self.ue()
        return (k + 1) // 2 if k & 1 else -(k // 2)


def rbsp(nal: bytes) -> bytes:
    """The NAL unit payload without its header byte and emulation prevention."""
    out = bytearray()
    zeros = 0
    for byte in nal[1:]:
        if zeros >= 2 and byte == 3:
            zeros = 0
            continue
        out.append(byte)
        zeros = zeros + 1 if byte == 0 else 0
    return bytes(out)


def split_nals(stream: bytes) -> list[bytes]:
    """NAL units of an Annex B stream, start codes removed."""
    starts = []
    i = 0
    n = len(stream)
    while i + 3 <= n:
        if stream[i] == 0 and stream[i + 1] == 0 and stream[i + 2] == 1:
            starts.append(i + 3)
            i += 3
        else:
            i += 1
    nals = []
    for k, start in enumerate(starts):
        end = starts[k + 1] - 3 if k + 1 < len(starts) else n
        # A 4-byte start code leaves one zero at the end of the previous unit.
        while end > start and stream[end - 1] == 0 and k + 1 < len(starts):
            end -= 1
        nals.append(stream[start:end])
    return nals


def skip_scaling_list(r: BitReader, size: int) -> None:
    last = nxt = 8
    for _ in range(size):
        if nxt != 0:
            nxt = (last + r.se() + 256) % 256
        last = nxt if nxt != 0 else last


@dataclass
class Sps:
    profile: int
    constraints: int
    level: int
    chroma_format: int
    bit_depth: int
    max_ref_frames: int
    poc_type: int
    width: int
    height: int
    crop_width: int
    crop_height: int
    frame_mbs_only: bool
    vui: bool

    def describe(self) -> str:
        name = PROFILES.get(self.profile, f"profile {self.profile}")
        if self.profile == 66 and self.constraints & 0x40:
            name = "Constrained Baseline"
        elif self.profile == 100 and self.constraints & 0x0C == 0x0C:
            name = "Constrained High"
        chroma = {0: "4:0:0", 1: "4:2:0", 2: "4:2:2", 3: "4:4:4"}.get(self.chroma_format, "?")
        return (
            f"{name}, level {self.level / 10:.1f}, {chroma} {self.bit_depth}-bit, "
            f"coded {self.width}x{self.height}, shown {self.crop_width}x{self.crop_height}, "
            f"{self.max_ref_frames} reference frame(s), POC type {self.poc_type}, "
            f"{'progressive' if self.frame_mbs_only else 'interlaced allowed'}, "
            f"VUI {'yes' if self.vui else 'no'}"
        )


def parse_sps(nal: bytes) -> Sps:
    r = BitReader(rbsp(nal))
    profile = r.u(8)
    constraints = r.u(8)
    level = r.u(8)
    r.ue()  # seq_parameter_set_id
    chroma_format, bit_depth = 1, 8
    if profile in (100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134, 135):
        chroma_format = r.ue()
        if chroma_format == 3:
            r.u(1)
        bit_depth = r.ue() + 8
        r.ue()  # bit_depth_chroma_minus8
        r.u(1)  # qpprime_y_zero_transform_bypass_flag
        if r.u(1):  # seq_scaling_matrix_present_flag
            for i in range(8 if chroma_format != 3 else 12):
                if r.u(1):
                    skip_scaling_list(r, 16 if i < 6 else 64)
    r.ue()  # log2_max_frame_num_minus4
    poc_type = r.ue()
    if poc_type == 0:
        r.ue()
    elif poc_type == 1:
        r.u(1)
        r.se()
        r.se()
        for _ in range(r.ue()):
            r.se()
    max_ref_frames = r.ue()
    r.u(1)  # gaps_in_frame_num_value_allowed_flag
    width_mbs = r.ue() + 1
    height_units = r.ue() + 1
    frame_mbs_only = bool(r.u(1))
    if not frame_mbs_only:
        r.u(1)
    r.u(1)  # direct_8x8_inference_flag
    width = width_mbs * 16
    height = height_units * 16 * (1 if frame_mbs_only else 2)
    crop_width, crop_height = width, height
    if r.u(1):  # frame_cropping_flag
        left, right, top, bottom = r.ue(), r.ue(), r.ue(), r.ue()
        unit_x = 1 if chroma_format == 0 else 2
        unit_y = (1 if chroma_format == 0 or chroma_format == 3 else 2) * (1 if frame_mbs_only else 2)
        if chroma_format == 3:
            unit_y = 1 if frame_mbs_only else 2
        crop_width = width - unit_x * (left + right)
        crop_height = height - unit_y * (top + bottom)
    vui = bool(r.u(1))
    return Sps(profile, constraints, level, chroma_format, bit_depth, max_ref_frames, poc_type,
               width, height, crop_width, crop_height, frame_mbs_only, vui)


def parse_pps(nal: bytes) -> dict:
    r = BitReader(rbsp(nal))
    r.ue()  # pic_parameter_set_id
    r.ue()  # seq_parameter_set_id
    cabac = bool(r.u(1))
    r.u(1)  # bottom_field_pic_order_in_frame_present_flag
    slice_groups = r.ue() + 1
    return {"cabac": cabac, "slice_groups": slice_groups}


def parse_slice_type(nal: bytes) -> str:
    r = BitReader(rbsp(nal[:16]))
    r.ue()  # first_mb_in_slice
    return SLICE_TYPES.get(r.ue() % 5, "?")


@dataclass
class Command:
    seq: int
    path: str
    mtime_ns: int
    fields: dict
    data: bytes

    @property
    def codec(self) -> int:
        return int(self.fields.get("codecId", -1))

    def t_us(self, start_ns: int) -> int:
        if "t_us" in self.fields:
            return int(self.fields["t_us"])
        return (self.mtime_ns - start_ns) // 1000

    @property
    def decode_us(self) -> int | None:
        return int(self.fields["decode_us"]) if "decode_us" in self.fields else None


def read_dump(directory: str) -> list[Command]:
    commands = []
    for name in sorted(os.listdir(directory)):
        if not name.endswith(".raw"):
            continue
        path = os.path.join(directory, name)
        fields = {}
        data = b""
        with open(path, "r", encoding="ascii", errors="replace") as handle:
            for line in handle:
                key, _, value = line.rstrip("\n").partition(": ")
                if key == "data":
                    data = base64.b64decode(value)
                else:
                    fields[key] = value
        try:
            seq = int(name[:-4], 16)
        except ValueError:
            continue
        commands.append(Command(seq, path, os.stat(path).st_mtime_ns, fields, data))
    commands.sort(key=lambda c: c.seq)
    return commands


@dataclass
class AccessUnit:
    command: Command
    rects: list
    qps: list
    bitstream: bytes
    nals: list
    idr: bool
    slices: list


def parse_avc420(command: Command) -> AccessUnit:
    data = command.data
    if len(data) < 4:
        raise ValueError("metablock shorter than 4 bytes")
    count = int.from_bytes(data[0:4], "little")
    rect_end = 4 + 8 * count
    qp_end = rect_end + 2 * count
    if qp_end > len(data):
        raise ValueError(f"metablock with {count} rects is longer than the {len(data)}-byte PDU")
    rects = []
    for i in range(count):
        o = 4 + 8 * i
        rects.append(tuple(int.from_bytes(data[o + 2 * k:o + 2 * k + 2], "little") for k in range(4)))
    qps = []
    for i in range(count):
        qp_byte = data[rect_end + 2 * i]
        qps.append((qp_byte & 0x3F, (qp_byte >> 7) & 1, data[rect_end + 2 * i + 1]))
    bitstream = data[qp_end:]
    nals = split_nals(bitstream)
    idr = any(n and (n[0] & 0x1F) == 5 for n in nals)
    slices = [parse_slice_type(n) for n in nals if n and (n[0] & 0x1F) in (1, 5)]
    return AccessUnit(command, rects, qps, bitstream, nals, idr, slices)


@dataclass
class Segment:
    surface: int
    sps: Sps | None = None
    pps: dict | None = None
    units: list = field(default_factory=list)


def percentile(values: list, fraction: float):
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(round(fraction * (len(ordered) - 1))))]


def summary(values: list, unit: str = "") -> str:
    if not values:
        return "none"
    return (f"min {min(values)}{unit}, median {statistics.median(values):g}{unit}, "
            f"p95 {percentile(values, 0.95)}{unit}, max {max(values)}{unit}")


def report_segment(index: int, seg: Segment, start_ns: int) -> None:
    units = seg.units
    print(f"\nsegment {index}: surface {seg.surface}, {len(units)} access unit(s)")
    if seg.sps:
        print(f"  SPS: {seg.sps.describe()}")
    else:
        print("  SPS: none seen before the first slice (stream cannot start here)")
    if seg.pps:
        print(f"  PPS: {'CABAC' if seg.pps['cabac'] else 'CAVLC'}, {seg.pps['slice_groups']} slice group(s)")
    nal_counts: dict = {}
    for au in units:
        for nal in au.nals:
            kind = nal[0] & 0x1F if nal else -1
            nal_counts[kind] = nal_counts.get(kind, 0) + 1
    print("  NAL units: " + ", ".join(f"{NAL_NAMES.get(k, f'type {k}')} {v}" for k, v in sorted(nal_counts.items())))
    slice_types: dict = {}
    for au in units:
        for s in au.slices:
            slice_types[s] = slice_types.get(s, 0) + 1
    print("  slice types: " + ", ".join(f"{k} {v}" for k, v in sorted(slice_types.items())))
    print(f"  slices per access unit: {summary([len(au.slices) for au in units])}")
    idr_at = [i for i, au in enumerate(units) if au.idr]
    gaps = [b - a for a, b in zip(idr_at, idr_at[1:])]
    print(f"  IDR access units: {len(idr_at)} at {idr_at[:12]}{' ...' if len(idr_at) > 12 else ''}; "
          f"spacing {summary(gaps)}")
    sizes = [len(au.bitstream) for au in units]
    print(f"  access unit bytes: {summary(sizes)}; total {sum(sizes)}")
    idr_sizes = [len(au.bitstream) for au in units if au.idr]
    other_sizes = [len(au.bitstream) for au in units if not au.idr]
    print(f"  IDR bytes: {summary(idr_sizes)}; non-IDR bytes: {summary(other_sizes)}")
    print(f"  region rects per update: {summary([len(au.rects) for au in units])}")
    if seg.sps:
        area = seg.sps.crop_width * seg.sps.crop_height
        covered = []
        for au in units:
            covered.append(round(100 * sum((r[2] - r[0]) * (r[3] - r[1]) for r in au.rects) / area, 1))
        print(f"  region area, % of the frame (sum of rects): {summary(covered, '%')}")
    qps = [q[0] for au in units for q in au.qps]
    print(f"  region QP: {summary(qps)}; progressive (refinement) flags set: "
          f"{sum(q[1] for au in units for q in au.qps)}")
    dests = {}
    for au in units:
        f = au.command.fields
        key = (f.get("left"), f.get("top"), f.get("right"), f.get("bottom"))
        dests[key] = dests.get(key, 0) + 1
    print("  destination rects: " + ", ".join(f"{k[0]},{k[1]}-{k[2]},{k[3]} x{v}" for k, v in
                                               sorted(dests.items(), key=lambda kv: -kv[1])[:4]))
    times = [au.command.t_us(start_ns) for au in units]
    deltas = [round((b - a) / 1000, 1) for a, b in zip(times, times[1:])]
    if times:
        span = (times[-1] - times[0]) / 1e6
        rate = (len(units) - 1) / span if span > 0 else 0
        print(f"  received over {span:.2f} s, {rate:.1f} updates/s; gap between updates {summary(deltas, ' ms')}")
    decode = [au.command.decode_us for au in units if au.command.decode_us is not None]
    if decode:
        print(f"  FreeRDP GDI (FFmpeg decode, colour conversion, copy), us: {summary(decode)}")
        failed = sum(1 for au in units if au.command.fields.get("status", "0") != "0")
        if failed:
            print(f"  FreeRDP GDI refused {failed} update(s)")


def write_segment(out: str, name: str, index: int, seg: Segment, start_ns: int) -> None:
    stem = os.path.join(out, f"{name}-{index}")
    offset = 0
    with open(stem + ".h264", "wb") as h264, open(stem + ".idx", "w", encoding="ascii") as idx:
        idx.write("avc420 1\n")
        sps = seg.sps
        if sps:
            idx.write(f"size {sps.width} {sps.height} {sps.crop_width} {sps.crop_height}\n")
        for au in seg.units:
            f = au.command.fields
            h264.write(au.bitstream)
            idx.write(f"au {offset} {len(au.bitstream)} {int(au.idr)} {f.get('frameid', 0)} "
                      f"{f.get('left', 0)} {f.get('top', 0)} {f.get('right', 0)} {f.get('bottom', 0)} "
                      f"{len(au.rects)} {au.command.t_us(start_ns)}\n")
            offset += len(au.bitstream)
    print(f"  wrote {stem}.h264 ({offset} bytes) and {stem}.idx")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("dump", help="directory of .raw surface commands (avc420-capture or FreeRDP's dump)")
    parser.add_argument("--out", help="write .h264 and .idx files here")
    parser.add_argument("--name", default="avc420", help="file name prefix (default avc420)")
    args = parser.parse_args()

    commands = read_dump(args.dump)
    if not commands:
        print(f"no .raw surface commands in {args.dump}", file=sys.stderr)
        return 1
    start_ns = commands[0].mtime_ns

    codecs: dict = {}
    for c in commands:
        codecs[c.codec] = codecs.get(c.codec, 0) + 1
    print(f"{len(commands)} surface command(s): " + ", ".join(
        f"{CODEC_NAMES.get(k, 'codec')} 0x{k:04X} x{v}" for k, v in sorted(codecs.items())))
    if any(k in codecs for k in CODEC_AVC444):
        print("note: AVC444 updates are outside T16 and are not extracted; turn AVC444 off (/gfx:avc420)")

    segments: list[Segment] = []
    current: dict = {}
    errors = 0
    for c in commands:
        if c.codec != CODEC_AVC420:
            continue
        surface = int(c.fields.get("surfaceId", 0))
        try:
            au = parse_avc420(c)
        except ValueError as exc:
            errors += 1
            print(f"{os.path.basename(c.path)}: {exc}", file=sys.stderr)
            continue
        sps = next((parse_sps(n) for n in au.nals if n and (n[0] & 0x1F) == 7), None)
        pps = next((parse_pps(n) for n in au.nals if n and (n[0] & 0x1F) == 8), None)
        seg = current.get(surface)
        if seg is None or (sps and seg.sps and (sps.width, sps.height) != (seg.sps.width, seg.sps.height)):
            seg = Segment(surface)
            segments.append(seg)
            current[surface] = seg
        if sps and not seg.sps:
            seg.sps = sps
        if pps and not seg.pps:
            seg.pps = pps
        seg.units.append(au)

    if not segments:
        print("no AVC420 updates: was the client run with /gfx:avc420 against a host that sends them?")
        return 1
    if errors:
        print(f"{errors} AVC420 command(s) could not be parsed")
    if args.out:
        os.makedirs(args.out, exist_ok=True)
    for i, seg in enumerate(segments):
        report_segment(i, seg, start_ns)
        if args.out:
            write_segment(args.out, args.name, i, seg, start_ns)
    return 0


if __name__ == "__main__":
    sys.exit(main())
