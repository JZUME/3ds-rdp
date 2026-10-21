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
	bin="$(find "${work}/${name}" -type f -path "${glob}" | head -n 1)"
	if [[ -z "${bin}" ]]; then
		echo "${name}: no ${glob} in ${url}" >&2
		exit 1
	fi
	install -D -m 0755 "${bin}" "${dest}/${name}"
}

fetch makerom "${MAKEROM_URL}" "*/makerom"
fetch bannertool "${BANNERTOOL_URL}" "*linux*/bannertool"
echo "installed makerom ${MAKEROM_VERSION} and bannertool ${BANNERTOOL_VERSION} in ${dest}"
