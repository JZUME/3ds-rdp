#!/usr/bin/env bash
# Cross-build OpenSSL and the WinPR subset for the 3DS, then link the WinPR
# primitives test into a .3dsx (T04).
#
# Run inside devkitPro's toolchain (the devkitpro/devkitarm image, or a
# 3ds-dev install with DEVKITPRO/DEVKITARM set). Needs git, cmake >= 3.13,
# ninja or make, perl and python3.
#
# Upstream FreeRDP is fetched pristine (same pin as the desktop reference
# build), exported into a separate tree, and the patches and platform module
# under ports/winpr/ are applied there. See docs/winpr-3ds.md.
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

: "${DEVKITPRO:?set DEVKITPRO (source /etc/profile.d/devkit-env.sh)}"
: "${DEVKITARM:?set DEVKITARM (source /etc/profile.d/devkit-env.sh)}"
export PATH="${DEVKITARM}/bin:${DEVKITPRO}/tools/bin:${PATH}"

WORK="${FREERDP_WORK_DIR:-${ROOT}/.freerdp}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 2)}"
FREERDP_SRC="${WORK}/src/freerdp"
OPENSSL_SRC="${WORK}/src/openssl"
OUT="${WORK}/3ds"
PATCHED_SRC="${OUT}/src/freerdp"
OPENSSL_BUILD="${OUT}/build/openssl"
OPENSSL_PREFIX="${OUT}/install/openssl"
WINPR_BUILD="${OUT}/build/winpr"
WINPR_PREFIX="${OUT}/install/winpr"
PORT="${ROOT}/ports/winpr"
COMPAT_INCLUDE="${PORT}/n3ds/include"

mkdir -p "${WORK}/src" "${OUT}/build"
fetch "${FREERDP_SRC}" "${FREERDP_REPO}" "${FREERDP_TAG}" "${FREERDP_COMMIT}"
fetch "${OPENSSL_SRC}" "${OPENSSL_REPO}" "${OPENSSL_TAG}" "${OPENSSL_COMMIT}"

# --- OpenSSL ----------------------------------------------------------------
# Entropy: --with-rand-seed=getrandom uses getentropy(), which the WinPR
# platform module backs with the 3DS PS service (n3ds_entropy.c).
openssl_options=("${OPENSSL_CONFIG_OPTIONS[@]}" --with-rand-seed=getrandom)
openssl_stamp="${OPENSSL_COMMIT} ${openssl_options[*]} $(sha256sum "${ROOT}/ports/openssl/3ds.conf" | cut -d' ' -f1)"
if [[ "$(cat "${OPENSSL_PREFIX}/.stamp" 2>/dev/null)" != "${openssl_stamp}" ]]; then
	log "building OpenSSL ${OPENSSL_TAG} for 3DS"
	rm -rf "${OPENSSL_BUILD}" "${OPENSSL_PREFIX}"
	mkdir -p "${OPENSSL_BUILD}"
	(
		cd "${OPENSSL_BUILD}"
		run_logged configure.log "${OPENSSL_SRC}/Configure" --config="${ROOT}/ports/openssl/3ds.conf" \
			3ds-arm "${openssl_options[@]}" --prefix="${OPENSSL_PREFIX}" --libdir=lib
		run_logged build.log make -j"${JOBS}" build_libs
		run_logged install.log make install_dev
	)
	echo "${openssl_stamp}" >"${OPENSSL_PREFIX}/.stamp"
else
	log "OpenSSL ${OPENSSL_TAG} for 3DS already built"
fi

# --- Patched WinPR tree -----------------------------------------------------
log "exporting FreeRDP ${FREERDP_TAG} and applying ports/winpr"
rm -rf "${PATCHED_SRC}"
mkdir -p "${PATCHED_SRC}"
git -C "${FREERDP_SRC}" archive --format=tar HEAD winpr cmake LICENSE | tar -x -C "${PATCHED_SRC}"
# The tree is not a git checkout, but it may sit inside one (the default
# .freerdp/ is inside this repository); stop git apply from finding that.
for patch in "${PORT}"/patches/*.patch; do
	if ! (cd "${PATCHED_SRC}" && GIT_CEILING_DIRECTORIES="$(dirname "${PATCHED_SRC}")" \
		git apply -p1 "${patch}"); then
		echo "patch did not apply: ${patch}" >&2
		exit 1
	fi
done
mkdir -p "${PATCHED_SRC}/winpr/libwinpr/n3ds"
cp "${PORT}"/n3ds/src/* "${PATCHED_SRC}/winpr/libwinpr/n3ds/"
cp "${PORT}/n3ds/public/winpr/n3ds.h" "${PATCHED_SRC}/winpr/include/winpr/n3ds.h"

# --- WinPR ------------------------------------------------------------------
generator=()
if command -v ninja >/dev/null 2>&1; then
	generator=(-G Ninja)
fi

log "configuring WinPR for 3DS"
rm -rf "${WINPR_BUILD}" "${WINPR_PREFIX}"
# The compat headers must come before libctru's include directory, which the
# toolchain adds with -isystem, so they go in as -I. __LINUX_ERRNO_EXTENSIONS__
# exposes newlib's ESHUTDOWN, EUSERS, ... that WinPR's winsock maps.
CFLAGS="-I${COMPAT_INCLUDE} -D__LINUX_ERRNO_EXTENSIONS__ -fdata-sections" \
	run_logged "${OUT}/build/winpr-configure.log" cmake -S "${PATCHED_SRC}/winpr" -B "${WINPR_BUILD}" \
	"${generator[@]}" \
	-DCMAKE_TOOLCHAIN_FILE="${DEVKITPRO}/cmake/3DS.cmake" \
	-C "${ROOT}/cmake/winpr-3ds.cmake" \
	-DCMAKE_BUILD_TYPE=MinSizeRel \
	-DCMAKE_INSTALL_PREFIX="${WINPR_PREFIX}" \
	-DOPENSSL_ROOT_DIR="${OPENSSL_PREFIX}" \
	-DOPENSSL_USE_STATIC_LIBS=TRUE

log "building WinPR"
run_logged "${OUT}/build/winpr-build.log" cmake --build "${WINPR_BUILD}" -j "${JOBS}"
run_logged "${OUT}/build/winpr-install.log" cmake --install "${WINPR_BUILD}"

# --- Test .3dsx ---------------------------------------------------------------
log "linking tests/winpr-3ds"
run_logged "${OUT}/build/winpr-test.log" make -C "${ROOT}/tests/winpr-3ds" -j"${JOBS}" \
	WINPR_PREFIX="${WINPR_PREFIX}" OPENSSL_PREFIX="${OPENSSL_PREFIX}" COMPAT_INCLUDE="${COMPAT_INCLUDE}"

TEST_DIR="${ROOT}/tests/winpr-3ds"

# Weakly referenced symbols that must have been forced in (ports/winpr/winpr-3ds.mk).
# If one is missing the binary still links, but RAND or pthread keys fail at run time.
symbols="$(arm-none-eabi-nm "${TEST_DIR}/winpr-test.elf")"
for symbol in getentropy _getentropy_r __syscall_tls_create __syscall_tls_set __syscall_tls_get \
	__syscall_tls_delete; do
	if ! grep -qE " T ${symbol}\$" <<<"${symbols}"; then
		echo "winpr-test.elf: ${symbol} is not defined; check WINPR_3DS_LDFLAGS" >&2
		exit 1
	fi
done

# --- Report -----------------------------------------------------------------
echo
echo "FreeRDP ${FREERDP_TAG} (${FREERDP_COMMIT}), WinPR only"
echo "OpenSSL ${OPENSSL_TAG} (${OPENSSL_COMMIT})"
echo "toolchain: $(arm-none-eabi-gcc --version | head -n 1)"
echo
echo "WinPR configure results (winpr/config.h):"
grep -E '^(#define|/\* #undef) (WINPR_HAVE|WITH_)' "${WINPR_BUILD}/include/winpr/config.h" |
	sed -e 's|^#define \([A-Z0-9_]*\).*|  \1 = yes|' -e 's|^/\* #undef \([A-Z0-9_]*\) \*/|  \1 = no|'
echo
echo "libraries:"
ls -l "${WINPR_PREFIX}"/lib/libwinpr3.a "${OPENSSL_PREFIX}"/lib/libcrypto.a "${OPENSSL_PREFIX}"/lib/libssl.a |
	awk '{print "  " $5 "  " $NF}'
echo
echo "test binary: ${TEST_DIR}/winpr-test.3dsx ($(stat -c %s "${TEST_DIR}/winpr-test.3dsx") bytes)"
arm-none-eabi-size "${TEST_DIR}/winpr-test.elf"
echo
echo "retained bytes by upstream directory (--gc-sections):"
# The report expects object paths like winpr/libwinpr/..., i.e. relative to
# the directory above the standalone WinPR build.
READELF=arm-none-eabi-readelf python3 "${ROOT}/scripts/freerdp-size-report.py" \
	"${TEST_DIR}/winpr-test.map" "$(dirname "${WINPR_BUILD}")"
