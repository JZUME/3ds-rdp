#!/usr/bin/env bash
# Native desktop reference build of the minimal FreeRDP/WinPR profile (T03).
#
# Fetches the pinned FreeRDP and OpenSSL commits, builds a stripped static
# OpenSSL, then builds FreeRDP with cmake/freerdp-minimal.cmake and links the
# upstream Sample client (sfreerdp). Upstream sources are not modified.
#
# Linux only (GNU ld map files). Needs git, cmake >= 3.13, a C compiler,
# perl and make; ninja is used when present.
#
# Environment:
#   FREERDP_WORK_DIR  where sources and builds go (default: .freerdp/)
#   JOBS              parallel build jobs (default: nproc)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=scripts/freerdp-pins.sh
source "${ROOT}/scripts/freerdp-pins.sh"

WORK="${FREERDP_WORK_DIR:-${ROOT}/.freerdp}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 2)}"
FREERDP_SRC="${WORK}/src/freerdp"
OPENSSL_SRC="${WORK}/src/openssl"
OPENSSL_BUILD="${WORK}/build/openssl"
OPENSSL_PREFIX="${WORK}/install/openssl"
FREERDP_BUILD="${WORK}/build/freerdp"
MAP="${FREERDP_BUILD}/sfreerdp.map"

log() { printf '==> %s\n' "$*"; }

run_logged() {
	local logfile=$1
	shift
	if ! "$@" >"${logfile}" 2>&1; then
		tail -n 40 "${logfile}"
		echo "failed: $* (full log: ${logfile})" >&2
		exit 1
	fi
}

# fetch <dir> <repo> <tag> <commit>
fetch() {
	local dir=$1 repo=$2 tag=$3 commit=$4
	if [[ ! -d "${dir}/.git" ]]; then
		log "cloning ${repo} ${tag}"
		git -c advice.detachedHead=false clone --quiet --depth 1 --branch "${tag}" "${repo}" "${dir}"
	fi
	local head
	head="$(git -C "${dir}" rev-parse HEAD)"
	if [[ "${head}" != "${commit}" ]]; then
		echo "${dir} is at ${head}, expected ${commit} (${tag}); remove it and re-run" >&2
		exit 1
	fi
	if [[ -n "$(git -C "${dir}" status --porcelain)" ]]; then
		echo "${dir} has local changes; the reference build must use pristine upstream" >&2
		exit 1
	fi
}

mkdir -p "${WORK}/src" "${WORK}/build"
fetch "${FREERDP_SRC}" "${FREERDP_REPO}" "${FREERDP_TAG}" "${FREERDP_COMMIT}"
fetch "${OPENSSL_SRC}" "${OPENSSL_REPO}" "${OPENSSL_TAG}" "${OPENSSL_COMMIT}"

# --- OpenSSL ----------------------------------------------------------------
openssl_stamp="${OPENSSL_COMMIT} ${OPENSSL_CONFIG_OPTIONS[*]}"
if [[ "$(cat "${OPENSSL_PREFIX}/.stamp" 2>/dev/null)" != "${openssl_stamp}" ]]; then
	log "building OpenSSL ${OPENSSL_TAG}"
	rm -rf "${OPENSSL_BUILD}" "${OPENSSL_PREFIX}"
	mkdir -p "${OPENSSL_BUILD}"
	(
		cd "${OPENSSL_BUILD}"
		run_logged configure.log "${OPENSSL_SRC}/Configure" "${OPENSSL_CONFIG_OPTIONS[@]}" \
			--prefix="${OPENSSL_PREFIX}" --libdir=lib \
			-Os -ffunction-sections -fdata-sections
		run_logged build.log make -j"${JOBS}" build_libs
		run_logged install.log make install_dev
	)
	echo "${openssl_stamp}" >"${OPENSSL_PREFIX}/.stamp"
else
	log "OpenSSL ${OPENSSL_TAG} already built"
fi

# --- FreeRDP ----------------------------------------------------------------
generator=()
if command -v ninja >/dev/null 2>&1; then
	generator=(-G Ninja)
fi

log "configuring FreeRDP ${FREERDP_TAG}"
rm -rf "${FREERDP_BUILD}"
# LTO is turned off so the map file attributes code to real objects.
run_logged "${WORK}/build/freerdp-configure.log" cmake -S "${FREERDP_SRC}" -B "${FREERDP_BUILD}" \
	"${generator[@]}" \
	-C "${ROOT}/cmake/freerdp-minimal.cmake" \
	-DCMAKE_BUILD_TYPE=MinSizeRel \
	-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF \
	-DCMAKE_C_FLAGS="-ffunction-sections -fdata-sections" \
	-DCMAKE_EXE_LINKER_FLAGS="-Wl,--gc-sections -Wl,-Map=${MAP}" \
	-DOPENSSL_ROOT_DIR="${OPENSSL_PREFIX}" \
	-DOPENSSL_USE_STATIC_LIBS=TRUE

log "building FreeRDP (sfreerdp)"
run_logged "${WORK}/build/freerdp-build.log" cmake --build "${FREERDP_BUILD}" --target sfreerdp -j "${JOBS}"

SFREERDP="${FREERDP_BUILD}/client/Sample/sfreerdp"

# --- Report -----------------------------------------------------------------
echo
"${SFREERDP}" /version
echo "FreeRDP ${FREERDP_TAG} (${FREERDP_COMMIT})"
echo "OpenSSL ${OPENSSL_TAG} (${OPENSSL_COMMIT})"
echo "binary: ${SFREERDP}"
size "${SFREERDP}"
if command -v ldd >/dev/null 2>&1; then
	echo "dynamic dependencies:"
	ldd "${SFREERDP}"
fi
echo
echo "retained bytes by upstream directory (--gc-sections):"
python3 "${ROOT}/scripts/freerdp-size-report.py" "${MAP}" "${FREERDP_BUILD}"
