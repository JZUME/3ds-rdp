#!/usr/bin/env bash
# Print the 3DS toolchain versions used to build this project.
set -euo pipefail

echo "date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "DEVKITPRO=${DEVKITPRO:-unset}"
echo "DEVKITARM=${DEVKITARM:-unset}"

if [[ -n "${DEVKITARM:-}" && -x "${DEVKITARM}/bin/arm-none-eabi-gcc" ]]; then
	echo "gcc: $("${DEVKITARM}/bin/arm-none-eabi-gcc" --version | head -n 1)"
else
	echo "gcc: not found"
fi

if command -v 3dsxtool >/dev/null 2>&1; then
	echo "3dsxtool: $(command -v 3dsxtool)"
fi

pacman_bin=""
if command -v dkp-pacman >/dev/null 2>&1; then
	pacman_bin=dkp-pacman
elif command -v pacman >/dev/null 2>&1; then
	pacman_bin=pacman
fi

if [[ -n "${pacman_bin}" ]]; then
	echo "packages:"
	"${pacman_bin}" -Q 2>/dev/null | grep -E '^(devkitARM|devkitarm-|libctru|citro2d|citro3d|3dstools|picasso|tex3ds|general-tools|devkit-env) ' || true
else
	echo "packages: pacman not available"
fi
