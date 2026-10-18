#!/usr/bin/env python3
"""Summarise which FreeRDP/WinPR code survives a --gc-sections link.

Reads a GNU ld map file (-Wl,-Map=...) and prints the bytes each upstream
source directory contributes to the final image. Archive members in the map
are named by basename only (libfreerdp3.a(bitmap.c.o) could be gdi, cache or
codec), so the CMake build directory is scanned to tell same-named objects
apart by the sections they define.

Build with -ffunction-sections -fdata-sections and without LTO, otherwise
everything is attributed to the LTO partitions instead of real objects.
Mergeable string literals (.rodata.*.str1.1) cannot be attributed: ld folds
them all into one input section. They are reported on a line of their own
and left out of the FreeRDP/WinPR total.

usage: freerdp-size-report.py <linker.map> <cmake-build-dir>... [--objects]

Several build directories can be given when WinPR and FreeRDP were built
separately (the 3DS cross-build); objects are named relative to each.

Set READELF to use a cross readelf (e.g. arm-none-eabi-readelf).
"""
import os
import re
import subprocess
import sys
from collections import defaultdict

ALLOC = (".text", ".rodata", ".data", ".bss", ".tbss", ".tdata")
LIBS = {"winpr": "winpr", "freerdp": "libfreerdp", "freerdp-client": "client/common"}
MEMBER = re.compile(r"lib(winpr|freerdp|freerdp-client)3\.a\((.+\.o)\)$")
NAMED = re.compile(r"^ (\.\S+)\s+0x[0-9a-f]+\s+0x([0-9a-f]+)\s+(\S+)$")
SECTION = re.compile(r"^ (\.\S+)$")
WRAPPED = re.compile(r"^\s+0x[0-9a-f]+\s+0x([0-9a-f]+)\s+(\S+)$")
OBJDIR = re.compile(r"/CMakeFiles/[^/]+\.dir/")
ARCHIVE = re.compile(r"([^/(]+\.a)\([^)]+\)$")
MERGED = re.compile(r"\.str\d*\.\d+$")
MERGED_KEY = "(merged string literals, all objects)"


def scan_objects(build_dir):
	"""Map (lib, basename) -> [(source-relative dir, set of section names)]."""
	readelf = os.environ.get("READELF", "readelf")
	objects = defaultdict(list)
	for root, _, files in os.walk(build_dir):
		for name in files:
			# foo.c.o from desktop CMake, foo.o from devkitPro's platform files
			if not name.endswith(".o"):
				continue
			path = os.path.join(root, name)
			rel = os.path.relpath(path, build_dir)
			lib = next((k for k, v in LIBS.items() if rel.startswith(v + "/")), None)
			if lib is None:
				continue
			# winpr/libwinpr/CMakeFiles/winpr.dir/sspi/NTLM/ntlm.c.o -> winpr/libwinpr/sspi/NTLM
			src_dir = os.path.dirname(OBJDIR.sub("/", "/" + rel)).lstrip("/")
			out = subprocess.run([readelf, "-SW", path], capture_output=True, text=True).stdout
			sections = set(re.findall(r"\]\s+(\.\S+)", out))
			objects[(lib, name)].append((src_dir, sections))
	return objects


def resolve(objects, lib, member, section):
	candidates = objects.get((lib, member), [])
	if len(candidates) == 1:
		return candidates[0][0]
	for src_dir, sections in candidates:
		if section in sections:
			return src_dir
	return f"{LIBS[lib]}/?"


def main(map_path, build_dirs, show_objects):
	objects = defaultdict(list)
	for build_dir in build_dirs:
		for key, found in scan_objects(build_dir).items():
			objects[key].extend(found)
	by_dir = defaultdict(int)
	by_obj = defaultdict(int)
	in_memory_map = False
	pending = None
	with open(map_path, encoding="utf-8", errors="replace") as fh:
		for line in fh:
			if line.startswith("Linker script and memory map"):
				in_memory_map = True
				continue
			if not in_memory_map:
				continue
			m = NAMED.match(line)
			if m:
				section, size, obj = m.groups()
			else:
				s = SECTION.match(line)
				w = WRAPPED.match(line)
				if s:
					pending = s.group(1)
					continue
				if not (w and pending):
					pending = None
					continue
				section, (size, obj) = pending, w.groups()
			pending = None
			if not section.startswith(ALLOC):
				continue
			if MERGED.search(section):
				# ld merges the string literals of every object into the first
				# such input section, so the size says nothing about this one.
				by_dir[MERGED_KEY] += int(size, 16)
				by_obj[MERGED_KEY] += int(size, 16)
				continue
			member = MEMBER.search(obj)
			if not member:
				# Other static archives (libcrypto.a, libssl.a, libc.a...) are
				# reported as a single line each.
				other = ARCHIVE.search(obj)
				if other:
					by_dir[other.group(1)] += int(size, 16)
					by_obj[other.group(1)] += int(size, 16)
				continue
			lib, name = member.groups()
			src_dir = resolve(objects, lib, name, section)
			by_dir[src_dir] += int(size, 16)
			by_obj[f"{src_dir}/{name[:-2]}"] += int(size, 16)

	rows = by_obj if show_objects else by_dir
	total = sum(n for k, n in by_dir.items() if not k.endswith(".a") and k != MERGED_KEY)
	width = max(len(k) for k in rows) + 2
	for key, n in sorted(rows.items(), key=lambda kv: -kv[1]):
		print(f"{key:<{width}}{n:>9}")
	print(f"{'FreeRDP/WinPR total':<{width}}{total:>9}")


if __name__ == "__main__":
	args = [a for a in sys.argv[1:] if a != "--objects"]
	if len(args) < 2:
		sys.exit(f"usage: {sys.argv[0]} <linker.map> <cmake-build-dir>... [--objects]")
	main(args[0], args[1:], "--objects" in sys.argv[1:])
