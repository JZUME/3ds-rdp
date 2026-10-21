#!/usr/bin/env bash
# Windows build of the AVC420 capture client (T16), cross-compiled on Linux.
#
# Builds the pinned OpenSSL and FreeRDP with MinGW-w64, static, with
# cmake/freerdp-avc420-capture-windows.cmake (graphics pipeline, H.264 through
# Media Foundation), then tests/avc420-host/avc420_capture.c against them, and
# zips avc420-capture.exe with its instructions. The .exe runs on a stock
# Windows 10 or 11 machine: nothing to install, no Python. Upstream sources
# are not modified. See docs/avc420-3ds.md.
#
# Needs git, cmake, ninja or make, perl and the MinGW-w64 cross compiler
# (Debian/Ubuntu: mingw-w64; its POSIX-threads variant is used).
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
OPENSSL_SRC="${WORK}/src/openssl"
OPENSSL_BUILD="${WORK}/build/openssl-mingw64"
PREFIX="${WORK}/install/mingw64"
FREERDP_BUILD="${WORK}/build/freerdp-avc420-mingw64"
CAPTURE_BUILD="${WORK}/build/avc420-capture-mingw64"
OUT="${WORK}/avc420/windows"
CROSS=x86_64-w64-mingw32-

command -v "${CROSS}gcc-posix" >/dev/null || { echo "needs ${CROSS}gcc-posix (the mingw-w64 package)" >&2; exit 1; }

mkdir -p "${WORK}/src" "${WORK}/build"
fetch "${FREERDP_SRC}" "${FREERDP_REPO}" "${FREERDP_TAG}" "${FREERDP_COMMIT}"
fetch "${OPENSSL_SRC}" "${OPENSSL_REPO}" "${OPENSSL_TAG}" "${OPENSSL_COMMIT}"

generator=()
if command -v ninja >/dev/null 2>&1; then
	generator=(-G Ninja)
fi

# --- OpenSSL ----------------------------------------------------------------
# The 3DS options, for Windows, but with OpenSSL's sockets: without them
# FreeRDP's HTTP code needs ports/freerdp/patches/0002, which is not applied
# here (upstream stays unmodified).
openssl_options=()
for option in "${OPENSSL_CONFIG_OPTIONS[@]}"; do
	[[ "${option}" == no-sock ]] || openssl_options+=("${option}")
done
openssl_stamp="${OPENSSL_COMMIT} mingw64 ${openssl_options[*]}"
if [[ "$(cat "${PREFIX}/.openssl-stamp" 2>/dev/null)" != "${openssl_stamp}" ]]; then
	log "building OpenSSL ${OPENSSL_TAG} for Windows"
	rm -rf "${OPENSSL_BUILD}"
	mkdir -p "${OPENSSL_BUILD}" "${PREFIX}"
	(
		cd "${OPENSSL_BUILD}"
		run_logged configure.log "${OPENSSL_SRC}/Configure" mingw64 "${openssl_options[@]}" \
			--cross-compile-prefix="${CROSS}" --prefix="${PREFIX}" --libdir=lib -O2
		run_logged build.log make -j"${JOBS}" build_libs
		run_logged install.log make install_dev
	)
	echo "${openssl_stamp}" >"${PREFIX}/.openssl-stamp"
else
	log "OpenSSL ${OPENSSL_TAG} for Windows already built"
fi

# --- FreeRDP ----------------------------------------------------------------
# MinGW-w64's string.h declares strndup, so WinPR's check finds it, but its
# static runtime has none: WinPR's own is used instead.
log "configuring FreeRDP ${FREERDP_TAG} for Windows"
rm -rf "${FREERDP_BUILD}"
run_logged "${WORK}/build/freerdp-avc420-mingw64-configure.log" cmake -S "${FREERDP_SRC}" -B "${FREERDP_BUILD}" \
	"${generator[@]}" \
	-C "${ROOT}/cmake/freerdp-avc420-capture-windows.cmake" \
	-DCMAKE_TOOLCHAIN_FILE="${FREERDP_SRC}/scripts/mingw64.cmake" \
	-DCMAKE_VERBOSE_MAKEFILE=OFF \
	-DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_INSTALL_PREFIX="${PREFIX}" \
	-DCMAKE_PREFIX_PATH="${PREFIX}" \
	-DOPENSSL_ROOT_DIR="${PREFIX}" \
	-DOPENSSL_USE_STATIC_LIBS=TRUE \
	-DWINPR_HAVE_STRNDUP=0

log "building and installing FreeRDP for Windows"
run_logged "${WORK}/build/freerdp-avc420-mingw64-build.log" cmake --build "${FREERDP_BUILD}" -j "${JOBS}"
run_logged "${WORK}/build/freerdp-avc420-mingw64-install.log" cmake --install "${FREERDP_BUILD}"

# --- The capture client -----------------------------------------------------
log "building avc420-capture.exe"
rm -rf "${CAPTURE_BUILD}"
run_logged "${WORK}/build/avc420-capture-mingw64-configure.log" cmake -S "${ROOT}/tests/avc420-host" \
	-B "${CAPTURE_BUILD}" "${generator[@]}" \
	-DCMAKE_TOOLCHAIN_FILE="${FREERDP_SRC}/scripts/mingw64.cmake" \
	-DCMAKE_VERBOSE_MAKEFILE=OFF \
	-DCMAKE_BUILD_TYPE=Release \
	-DWinPR_DIR="${PREFIX}/lib/cmake/WinPR3" \
	-DFreeRDP_DIR="${PREFIX}/lib/cmake/FreeRDP3" \
	-DFreeRDP-Client_DIR="${PREFIX}/lib/cmake/FreeRDP-Client3" \
	-DOPENSSL_ROOT_DIR="${PREFIX}" \
	-DOPENSSL_USE_STATIC_LIBS=TRUE
run_logged "${WORK}/build/avc420-capture-mingw64-build.log" cmake --build "${CAPTURE_BUILD}"

rm -rf "${OUT}"
mkdir -p "${OUT}/avc420-capture"
cp "${CAPTURE_BUILD}/avc420-capture.exe" "${OUT}/avc420-capture/"
"${CROSS}strip" "${OUT}/avc420-capture/avc420-capture.exe"
cp "${ROOT}/tests/avc420-host/README-windows.txt" "${OUT}/avc420-capture/README.txt"
sed "s/$/\r/" "${ROOT}/tests/avc420-host/capture-windows.bat" >"${OUT}/avc420-capture/capture-windows.bat"
sed -i "s/$/\r/" "${OUT}/avc420-capture/README.txt"
(cd "${OUT}" && rm -f avc420-capture-windows.zip && zip -qr avc420-capture-windows.zip avc420-capture)

echo
echo "built: ${OUT}/avc420-capture-windows.zip"
ls -l "${OUT}/avc420-capture/avc420-capture.exe"
echo "DLLs it needs (all should be Windows' own):"
"${CROSS}objdump" -p "${OUT}/avc420-capture/avc420-capture.exe" | grep "DLL Name" | sort -u
