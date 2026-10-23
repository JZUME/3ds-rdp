#!/usr/bin/env bash
# Cross-build the FreeRDP core for the 3DS and link it into 3ds-rdp.3dsx (T05).
#
# Runs scripts/winpr-3ds-build.sh first (OpenSSL, WinPR and the WinPR test
# .3dsx), then builds libfreerdp3 and libfreerdp-client3 from a pristine
# FreeRDP export plus ports/freerdp/patches, against that WinPR. Finally it
# rebuilds the app with the backend in source/rdp/ and prints sizes.
#
# Same requirements and environment as winpr-3ds-build.sh:
#   FREERDP_WORK_DIR  where sources and builds go (default: .freerdp/)
#   JOBS              parallel build jobs (default: nproc)
#   BUILD_CIA=1       also make 3ds-rdp.cia (needs scripts/cia-tools.sh first)
#   PROFILE=1         build the app with the T08/T09 profiling (docs/desktop-3ds.md#profile)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=scripts/freerdp-pins.sh
source "${ROOT}/scripts/freerdp-pins.sh"
# shellcheck source=scripts/freerdp-common.sh
source "${ROOT}/scripts/freerdp-common.sh"

: "${DEVKITPRO:?set DEVKITPRO (source /etc/profile.d/devkit-env.sh)}"
: "${DEVKITARM:?set DEVKITARM (source /etc/profile.d/devkit-env.sh)}"
export PATH="${DEVKITARM}/bin:${DEVKITPRO}/tools/bin:${PATH}"

WORK="${FREERDP_WORK_DIR:-${ROOT}/.freerdp}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 2)}"
FREERDP_SRC="${WORK}/src/freerdp"
OUT="${WORK}/3ds"
CORE_SRC="${OUT}/src/freerdp-core"
OPENSSL_PREFIX="${OUT}/install/openssl"
WINPR_PREFIX="${OUT}/install/winpr"
FREERDP_BUILD="${OUT}/build/freerdp"
FREERDP_PREFIX="${OUT}/install/freerdp"
COMPAT_INCLUDE="${ROOT}/ports/winpr/n3ds/include"

# --- OpenSSL, WinPR and the WinPR test (T04) --------------------------------
log "running scripts/winpr-3ds-build.sh"
"${ROOT}/scripts/winpr-3ds-build.sh"
echo

# --- Patched FreeRDP tree ---------------------------------------------------
# winpr/ is left out on purpose: FreeRDP is built against the installed 3DS
# WinPR, so its own copy must not be used by accident.
log "exporting FreeRDP ${FREERDP_TAG} and applying ports/freerdp"
rm -rf "${CORE_SRC}"
mkdir -p "${CORE_SRC}"
git -C "${FREERDP_SRC}" archive --format=tar HEAD -- . ':!winpr' | tar -x -C "${CORE_SRC}"
for patch in "${ROOT}"/ports/freerdp/patches/*.patch; do
	if ! (cd "${CORE_SRC}" && GIT_CEILING_DIRECTORIES="$(dirname "${CORE_SRC}")" \
		git apply -p1 "${patch}"); then
		echo "patch did not apply: ${patch}" >&2
		exit 1
	fi
done

# --- FreeRDP ------------------------------------------------------------------
generator=()
if command -v ninja >/dev/null 2>&1; then
	generator=(-G Ninja)
fi

log "configuring FreeRDP for 3DS"
rm -rf "${FREERDP_BUILD}" "${FREERDP_PREFIX}"
# Same compat headers and errno names as the WinPR build.
CFLAGS="-I${COMPAT_INCLUDE} -D__LINUX_ERRNO_EXTENSIONS__ -fdata-sections" \
	run_logged "${OUT}/build/freerdp-configure.log" cmake -S "${CORE_SRC}" -B "${FREERDP_BUILD}" \
	"${generator[@]}" \
	-DCMAKE_TOOLCHAIN_FILE="${DEVKITPRO}/cmake/3DS.cmake" \
	-C "${ROOT}/cmake/freerdp-3ds.cmake" \
	-DCMAKE_BUILD_TYPE=MinSizeRel \
	-DCMAKE_INSTALL_PREFIX="${FREERDP_PREFIX}" \
	-DWinPR_DIR="${WINPR_PREFIX}/lib/cmake/WinPR3" \
	-DOPENSSL_ROOT_DIR="${OPENSSL_PREFIX}" \
	-DOPENSSL_USE_STATIC_LIBS=TRUE

log "building FreeRDP"
run_logged "${OUT}/build/freerdp-build.log" cmake --build "${FREERDP_BUILD}" -j "${JOBS}"
run_logged "${OUT}/build/freerdp-install.log" cmake --install "${FREERDP_BUILD}"

# --- App .3dsx ----------------------------------------------------------------
# Always start clean, so no object from an earlier build is linked.
log "linking 3ds-rdp.3dsx with the FreeRDP backend"
make -C "${ROOT}" clean >/dev/null
app_targets=(all)
[[ "${BUILD_CIA:-}" == 1 ]] && app_targets=(cia)
run_logged "${OUT}/build/app.log" make -C "${ROOT}" -j"${JOBS}" "${app_targets[@]}" \
	FREERDP_PREFIX="${FREERDP_PREFIX}" WINPR_PREFIX="${WINPR_PREFIX}" \
	OPENSSL_PREFIX="${OPENSSL_PREFIX}" COMPAT_INCLUDE="${COMPAT_INCLUDE}" PROFILE="${PROFILE:-}"

ELF="${ROOT}/3ds-rdp.elf"
MAP="${ROOT}/build/3ds-rdp.map"
symbols="$(arm-none-eabi-nm "${ELF}")"
# Weakly referenced symbols (see winpr-3ds.mk), and proof that the
# FreeRDP core is in the binary, with the graphics
# pipeline's channels and its RemoteFX progressive decoder (T18).
for symbol in getentropy _getentropy_r __syscall_tls_create __syscall_tls_set __syscall_tls_get \
	__syscall_tls_delete freerdp_connect nla_client_begin freerdp_tls_connect SSL_connect gdi_init rdp_start \
	drdynvc_VirtualChannelEntryEx rdpgfx_DVCPluginEntry gdi_graphics_pipeline_init progressive_decompress; do
	if ! grep -qE " [Tt] ${symbol}\$" <<<"${symbols}"; then
		echo "3ds-rdp.elf: ${symbol} is not defined" >&2
		exit 1
	fi
done
# The profiling wraps are in a PROFILE=1 build only (T25).
if grep -qE " [Tt] __wrap_freerdp_image_copy" <<<"${symbols}"; then
	[[ "${PROFILE:-}" == 1 ]] || { echo "3ds-rdp.elf: profiling wraps in a build without PROFILE=1" >&2; exit 1; }
elif [[ "${PROFILE:-}" == 1 ]]; then
	echo "3ds-rdp.elf: PROFILE=1 but __wrap_freerdp_image_copy is not defined" >&2
	exit 1
fi

# --- Report -----------------------------------------------------------------
echo
echo "FreeRDP ${FREERDP_TAG} (${FREERDP_COMMIT}), core + client common + drdynvc/rdpgfx client channels"
echo "OpenSSL ${OPENSSL_TAG} (${OPENSSL_COMMIT})"
echo "toolchain: $(arm-none-eabi-gcc --version | head -n 1)"
[[ "${PROFILE:-}" == 1 ]] && echo "app built with PROFILE=1 (T08/T09 profiling)"
echo
echo "libraries:"
ls -l "${FREERDP_PREFIX}"/lib/libfreerdp3.a "${FREERDP_PREFIX}"/lib/libfreerdp-client3.a \
	"${WINPR_PREFIX}"/lib/libwinpr3.a "${OPENSSL_PREFIX}"/lib/libssl.a "${OPENSSL_PREFIX}"/lib/libcrypto.a |
	awk '{print "  " $5 "  " $NF}'
echo
echo "app binary: ${ROOT}/3ds-rdp.3dsx ($(stat -c %s "${ROOT}/3ds-rdp.3dsx") bytes)"
if [[ "${BUILD_CIA:-}" == 1 ]]; then
	echo "app CIA: ${ROOT}/3ds-rdp.cia ($(stat -c %s "${ROOT}/3ds-rdp.cia") bytes)"
fi
arm-none-eabi-size "${ELF}"
echo
echo "retained bytes by upstream directory (--gc-sections):"
# WinPR objects are named relative to the directory above its standalone
# build (winpr/libwinpr/...), FreeRDP's relative to its build directory.
READELF=arm-none-eabi-readelf python3 "${ROOT}/scripts/freerdp-size-report.py" \
	"${MAP}" "${OUT}/build" "${FREERDP_BUILD}"
