#!/usr/bin/env bash
# Loopback AVC420 capture (T16): FreeRDP's shadow server shares a virtual X
# display that a terminal is scrolling on, tests/avc420-host/avc420-capture
# connects with the graphics pipeline and AVC420 only and records every
# surface command, then scripts/avc420-extract.py turns them into H.264
# streams in OUT_DIR.
#
# This is FreeRDP's encoder (libx264 through FFmpeg), not Windows': it checks
# the tools end to end and gives a second stream to compare; it is not
# evidence about what a Windows host sends. See docs/avc420-3ds.md.
#
# Run scripts/avc420-capture-build.sh first. Needs Xvfb and xterm.
#
# Environment:
#   SIZE      desktop size (default 800x480)
#   SECONDS_  how long the client stays connected (default 12)
#   OUT_DIR   where the streams go (default .freerdp/avc420/loopback)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="${FREERDP_WORK_DIR:-${ROOT}/.freerdp}"
SHADOW="${WORK}/build/freerdp-avc420/server/shadow/cli/freerdp-shadow-cli"
CAPTURE="${ROOT}/tests/avc420-host/avc420-capture"
SIZE="${SIZE:-800x480}"
DURATION="${SECONDS_:-12}"
OUT_DIR="${OUT_DIR:-${WORK}/avc420/loopback}"
LOGS="${OUT_DIR}/logs"
DISPLAY_NUM=:97
PORT=3397
SHADOW_CONFIG="${WORK}/avc420/shadow-config"

for tool in Xvfb xterm openssl; do
	command -v "${tool}" >/dev/null || { echo "needs ${tool}" >&2; exit 1; }
done
[[ -x "${CAPTURE}" && -x "${SHADOW}" ]] || { echo "run scripts/avc420-capture-build.sh first" >&2; exit 1; }

rm -rf "${OUT_DIR}"
mkdir -p "${LOGS}" "${SHADOW_CONFIG}/freerdp/shadow"

# The shadow server wants its own TLS certificate.
key="${SHADOW_CONFIG}/freerdp/shadow/shadow.key"
crt="${SHADOW_CONFIG}/freerdp/shadow/shadow.crt"
if [[ ! -f "${crt}" ]]; then
	openssl req -x509 -newkey rsa:2048 -nodes -days 365 -subj /CN=localhost \
		-keyout "${key}" -out "${crt}" 2>/dev/null
fi

pids=()
cleanup() {
	for pid in "${pids[@]}"; do
		kill "${pid}" 2>/dev/null || true
	done
	wait 2>/dev/null || true
}
trap cleanup EXIT

Xvfb "${DISPLAY_NUM}" -screen 0 "${SIZE}x24" -nolisten tcp >"${LOGS}/xvfb.log" 2>&1 &
pids+=($!)
sleep 1

# Something like admin work in a terminal: lines scrolling in at about 25 a
# second, a pause where nothing moves, then whole screens of colour listings.
DISPLAY="${DISPLAY_NUM}" xterm -geometry 90x28+8+8 -fa Monospace -fs 9 -e bash -c \
	'sleep 2; for i in $(seq 1 100); do echo "$i $(date +%T.%N) $(head -c 30 /dev/urandom | base64)"; sleep 0.04; done;
	sleep 2; for d in /usr/bin /usr/lib /usr/share /etc; do ls -l --color=always "$d" | head -60; sleep 0.7; done;
	sleep 60' >"${LOGS}/xterm.log" 2>&1 &
pids+=($!)

XDG_CONFIG_HOME="${SHADOW_CONFIG}" DISPLAY="${DISPLAY_NUM}" \
	"${SHADOW}" /port:"${PORT}" /bind-address:127.0.0.1 \
	-auth -sec-nla -gfx-avc444 >"${LOGS}/shadow.log" 2>&1 &
pids+=($!)
sleep 2

echo "capturing ${DURATION} s of ${SIZE} from the shadow server"
"${CAPTURE}" --out "${OUT_DIR}/capture" --seconds "${DURATION}" --name loopback --no-activity \
	/v:127.0.0.1:"${PORT}" /u:capture /p:capture \
	/cert:ignore /sec:tls /size:"${SIZE}" /bpp:32 /gfx:AVC420 >"${LOGS}/client.log" 2>&1 || true
cat "${OUT_DIR}/capture/summary.txt"

# The full report, and the same .h264 and .idx files the client wrote, from the raw commands.
python3 "${ROOT}/scripts/avc420-extract.py" --out "${OUT_DIR}" --name loopback "${OUT_DIR}/capture/raw" |
	tee "${OUT_DIR}/report.txt"
