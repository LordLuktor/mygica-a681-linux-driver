#!/bin/bash
# Capture a few seconds of raw MPEG-TS from a locked ATSC channel and verify
# that the demodulator is actually recovering a valid transport stream.
#
# Usage:  ./capture-ts.sh <channels.conf> [service-name] [seconds]
#
# Generate a channels.conf first with, e.g.:
#   dvbv5-scan /usr/share/dvbv5/atsc/us-ATSC-center-frequencies-8VSB -o channels.conf
#
# A "VALID TS" verdict from tscheck.py means the tuner + demod + USB bridge
# are all working; anything downstream (no picture in a player) is a PSI/PID
# or application problem, not a driver problem.

set -e
CONF="${1:?usage: capture-ts.sh <channels.conf> [service-name] [seconds]}"
SVC="${2:-}"
SECS="${3:-6}"
OUT="$(mktemp --suffix=.ts)"

echo "Capturing ${SECS}s of raw MPEG-TS ..."
timeout "$SECS" dvbv5-zap -a 0 -f 0 -c "$CONF" -P -r -o "$OUT" ${SVC:+"$SVC"} >/dev/null 2>&1 || true

echo "First 512 bytes (each 188-byte packet starts with the 0x47 sync byte):"
echo "----------------------------------------------------------------------"
xxd "$OUT" | head -32
echo "----------------------------------------------------------------------"
python3 "$(dirname "$0")/tscheck.py" "$OUT"
rm -f "$OUT"
