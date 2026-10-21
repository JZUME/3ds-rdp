#!/usr/bin/env bash
# The MVD test kit (T16): what goes on the SD card for tests/mvd-3ds, laid out
# like the card. AVC420 streams captured from FreeRDP's shadow server at
# 400x240, 800x480 and 1200x720 (scripts/avc420-loopback.sh), named apart,
# with their reports, and mvd-test.3dsx if it has been built.
#
#   kit/3ds/mvd-test.3dsx
#   kit/3ds/3ds-rdp/avc420/loopback-<size>.h264, .idx
#   kit/reports/loopback-<size>.txt
#
# Run scripts/avc420-capture-build.sh first. Needs Xvfb and xterm.
#
# Environment:
#   KIT_DIR   where the kit goes (default .freerdp/avc420/kit)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="${FREERDP_WORK_DIR:-${ROOT}/.freerdp}"
KIT="${KIT_DIR:-${WORK}/avc420/kit}"
STREAMS="${KIT}/3ds/3ds-rdp/avc420"

rm -rf "${KIT}"
mkdir -p "${STREAMS}" "${KIT}/reports"

for size in 400x240 800x480 1200x720; do
	out="${WORK}/avc420/loopback-${size}"
	SIZE="${size}" OUT_DIR="${out}" "${ROOT}/scripts/avc420-loopback.sh" >"${KIT}/reports/loopback-${size}.txt"
	if [[ ! -s "${out}/loopback-0.h264" ]]; then
		echo "no AVC420 stream at ${size}; see ${out}/logs" >&2
		exit 1
	fi
	cp "${out}/loopback-0.h264" "${STREAMS}/loopback-${size}.h264"
	cp "${out}/loopback-0.idx" "${STREAMS}/loopback-${size}.idx"
	grep -E "surface command|SPS:|slices per|access unit bytes" "${KIT}/reports/loopback-${size}.txt" | sed "s/^/${size}: /"
done

if [[ -f "${ROOT}/tests/mvd-3ds/mvd-test.3dsx" ]]; then
	cp "${ROOT}/tests/mvd-3ds/mvd-test.3dsx" "${KIT}/3ds/"
fi
cp "${ROOT}/tests/mvd-3ds/README-kit.txt" "${KIT}/README.txt"
echo "kit: ${KIT}"
