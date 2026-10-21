#!/usr/bin/env bash
# Desktop FreeRDP for the AVC420 spike (T16).
#
# Builds the pinned FreeRDP with cmake/freerdp-avc420-capture.cmake (shared
# libraries with the graphics pipeline and H.264 through FFmpeg, and the X11
# shadow server as a loopback source), then builds the capture client in
# tests/avc420-host against that build tree. Upstream
# sources are not modified. See docs/avc420-3ds.md.
#
# Linux only. Needs what scripts/freerdp-reference-build.sh needs, plus the
# FFmpeg (libavcodec, libavutil, libswscale) and X11 (libx11, libxext,
# libxfixes, libxdamage, libxtst, libxrandr, libxinerama, libxkbfile) headers.
#
# Environment:
#   FREERDP_WORK_DIR  where sources and builds go (default: .freerdp/)
#   JOBS              parallel build jobs (default: nproc)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=scripts/freerdp-pins.sh
source "${ROOT}/scripts/freerdp-pins.sh"
# shellcheck source=scripts/freerdp-common.sh
source "${ROOT}/scripts/freerdp-common.sh"

WORK="${FREERDP_WORK_DIR:-${ROOT}/.freerdp}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 2)}"
FREERDP_SRC="${WORK}/src/freerdp"
BUILD="${WORK}/build/freerdp-avc420"

mkdir -p "${WORK}/src" "${WORK}/build"
fetch "${FREERDP_SRC}" "${FREERDP_REPO}" "${FREERDP_TAG}" "${FREERDP_COMMIT}"

generator=()
if command -v ninja >/dev/null 2>&1; then
	generator=(-G Ninja)
fi

# The system OpenSSL: this build talks to Windows and to the shadow server on
# the desktop, nothing here is measured for size.
log "configuring FreeRDP ${FREERDP_TAG} (AVC420 capture)"
rm -rf "${BUILD}"
run_logged "${WORK}/build/freerdp-avc420-configure.log" cmake -S "${FREERDP_SRC}" -B "${BUILD}" \
	"${generator[@]}" \
	-C "${ROOT}/cmake/freerdp-avc420-capture.cmake" \
	-DCMAKE_BUILD_TYPE=RelWithDebInfo

log "building libfreerdp-client3 and freerdp-shadow-cli"
run_logged "${WORK}/build/freerdp-avc420-build.log" cmake --build "${BUILD}" \
	--target freerdp-client freerdp-shadow-cli -j "${JOBS}"

log "building the capture client"
make -C "${ROOT}/tests/avc420-host" clean >/dev/null
run_logged "${WORK}/build/avc420-capture-build.log" \
	make -C "${ROOT}/tests/avc420-host" capture FREERDP_SRC="${FREERDP_SRC}" FREERDP_BUILD="${BUILD}"

SHADOW="${BUILD}/server/shadow/cli/freerdp-shadow-cli"
echo
echo "client: ${ROOT}/tests/avc420-host/avc420-capture"
echo "shadow: ${SHADOW}"
"${SHADOW}" /buildconfig | tr ' ' '\n' | grep -E '^WITH_(GFX_H264|VIDEO_FFMPEG|CHANNELS)=' || true
