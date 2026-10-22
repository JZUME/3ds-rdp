#!/usr/bin/env bash
# Install the pinned makerom and bannertool that `make cia` needs (x86_64 Linux).
# bannertool comes from the diasurgical fork: the original repository's release is gone.
# devkitPro does not ship either. Installs into $1, default $DEVKITPRO/tools/bin.
# Needs curl, unzip and sha256sum.
#
# Each zip and the binary taken from it are checked against the SHA-256 pinned
# here before anything is unzipped, installed or run. To bump a tool, download
# the new zip, check it, and update its version, both hashes and the path in the zip.
set -euo pipefail

MAKEROM_VERSION=0.18.4
MAKEROM_URL="https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v${MAKEROM_VERSION}/makerom-v${MAKEROM_VERSION}-ubuntu_x86_64.zip"
MAKEROM_ZIP_SHA256=dd596854718c195c6e3229286be485b122921715555af8ae5cf8e9a465d9f970
MAKEROM_PATH=makerom
MAKEROM_SHA256=38051b5d31f6fcec10fc073f2d610c1e95922e4ebb84850601ac3ea4dc591fa2

BANNERTOOL_VERSION=1.2.0
BANNERTOOL_URL="https://github.com/diasurgical/bannertool/releases/download/${BANNERTOOL_VERSION}/bannertool.zip"
BANNERTOOL_ZIP_SHA256=69768596f836acb3e3aeaa66e47c6ba560dde813c6dfcd33c8afc25fe29b7524
BANNERTOOL_PATH=linux-x86_64/bannertool
BANNERTOOL_SHA256=f1f73965c5154392fe29868d0fbad5da74c8f53fd30eeeca04c803f00b083125

if [[ "$(uname -s)/$(uname -m)" != Linux/x86_64 ]]; then
	echo "cia-tools.sh: the pinned builds are for x86_64 Linux, not $(uname -s)/$(uname -m)" >&2
	exit 1
fi

dest="${1:-${DEVKITPRO:?set DEVKITPRO or pass an install directory}/tools/bin}"
work="$(mktemp -d)"
trap 'rm -rf "${work}"' EXIT

# verify NAME FILE SHA256
verify() {
	if ! echo "$3  $2" | sha256sum -c --status; then
		echo "$1: SHA-256 mismatch for ${2#"${work}/"}" >&2
		echo "  expected $3" >&2
		echo "  got      $(sha256sum "$2" | cut -d' ' -f1)" >&2
		exit 1
	fi
}

# fetch NAME URL ZIP_SHA256 PATH_IN_ZIP BIN_SHA256
fetch() {
	local name="$1" url="$2" zip_sha="$3" path="$4" bin_sha="$5"
	curl -fsSL -o "${work}/${name}.zip" "${url}"
	verify "${name}" "${work}/${name}.zip" "${zip_sha}"
	mkdir -p "${work}/${name}"
	unzip -q "${work}/${name}.zip" "${path}" -d "${work}/${name}"
	verify "${name}" "${work}/${name}/${path}" "${bin_sha}"
	echo "${name}: ${zip_sha} ${url} (${path})"
	install -D -m 0755 "${work}/${name}/${path}" "${dest}/${name}"
}

fetch makerom "${MAKEROM_URL}" "${MAKEROM_ZIP_SHA256}" "${MAKEROM_PATH}" "${MAKEROM_SHA256}"
fetch bannertool "${BANNERTOOL_URL}" "${BANNERTOOL_ZIP_SHA256}" "${BANNERTOOL_PATH}" "${BANNERTOOL_SHA256}"
echo "installed makerom ${MAKEROM_VERSION} and bannertool ${BANNERTOOL_VERSION} in ${dest}"
