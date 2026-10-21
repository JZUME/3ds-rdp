#!/usr/bin/env bash
# Install the pinned makerom and bannertool that `make cia` needs (x86_64 Linux).
# bannertool comes from the diasurgical fork: the original repository's release is gone.
# devkitPro does not ship either. Installs into $1, default $DEVKITPRO/tools/bin.
# Needs curl and unzip.
set -euo pipefail

MAKEROM_VERSION=0.18.4
MAKEROM_URL="https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v${MAKEROM_VERSION}/makerom-v${MAKEROM_VERSION}-ubuntu_x86_64.zip"
BANNERTOOL_VERSION=1.2.0
BANNERTOOL_URL="https://github.com/diasurgical/bannertool/releases/download/${BANNERTOOL_VERSION}/bannertool.zip"

dest="${1:-${DEVKITPRO:?set DEVKITPRO or pass an install directory}/tools/bin}"
work="$(mktemp -d)"
trap 'rm -rf "${work}"' EXIT

# fetch NAME URL PATH_IN_ZIP_GLOB
fetch() {
	local name="$1" url="$2" glob="$3" bin
	curl -fsSL -o "${work}/${name}.zip" "${url}"
	echo "${name}: $(sha256sum "${work}/${name}.zip" | cut -d' ' -f1) ${url}"
	mkdir -p "${work}/${name}"
	unzip -q "${work}/${name}.zip" -d "${work}/${name}"
	# A zip can hold builds for several platforms: take the first that runs here
	# (126/127 is a binary for another architecture or C library).
	local candidate rc bin=""
	while IFS= read -r candidate; do
		chmod +x "${candidate}"
		rc=0
		"${candidate}" </dev/null >/dev/null 2>&1 || rc=$?
		if [[ "${rc}" != 126 && "${rc}" != 127 ]]; then
			bin="${candidate}"
			break
		fi
	done < <(find "${work}/${name}" -type f -path "${glob}" | sort)
	if [[ -z "${bin}" ]]; then
		echo "${name}: no ${glob} in ${url} runs on this machine; the zip holds:" >&2
		(cd "${work}/${name}" && find . -type f) >&2
		exit 1
	fi
	echo "${name}: using ${bin#"${work}/${name}/"}"
	install -D -m 0755 "${bin}" "${dest}/${name}"
}

fetch makerom "${MAKEROM_URL}" "*/makerom"
fetch bannertool "${BANNERTOOL_URL}" "*/bannertool"
echo "installed makerom ${MAKEROM_VERSION} and bannertool ${BANNERTOOL_VERSION} in ${dest}"
