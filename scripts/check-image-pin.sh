#!/usr/bin/env bash
# Check that every workflow container and the devcontainer use DEVKITARM_IMAGE
# from scripts/freerdp-pins.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
source scripts/freerdp-pins.sh

status=0
while IFS= read -r line; do
	image="$(sed -E 's/.*(devkitpro\/devkitarm[^"[:space:]]*).*/\1/' <<<"${line#*:}")"
	if [[ "${image}" != "${DEVKITARM_IMAGE}" ]]; then
		echo "${line%%:*}: ${image} is not ${DEVKITARM_IMAGE}" >&2
		status=1
	fi
done < <(grep -Hn 'devkitpro/devkitarm' .github/workflows/*.yml .devcontainer/devcontainer.json)
[[ "${status}" == 0 ]] && echo "devkitARM image pinned to ${DEVKITARM_IMAGE}"
exit "${status}"
