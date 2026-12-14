#!/bin/sh
# Boot the rtprobe image on QEMU (x86_64).
#
#   ./scripts/run-qemu.sh              boot and show the console
#   ./scripts/run-qemu.sh -capture     boot headless and save console frames
#
# QEMU is the target QNX documents for this SDP release; no QNX board needed.

set -e
IMG=${IMG:-build/rtprobe.ifs}
QEMU=${QEMU:-qemu-system-x86_64}
MEM=${MEM:-512}

if [ ! -f "$IMG" ]; then
    echo "no image at $IMG - run 'make ifs' first" >&2
    exit 1
fi

if [ "$1" = "-capture" ]; then
    OUT=${OUT:-img}
    mkdir -p "$OUT"
    python3 scripts/capture.py "$IMG" "$OUT" "${SECONDS_TO_RUN:-90}"
else
    "$QEMU" -smp 1 -m "$MEM" -kernel "$IMG" -serial stdio
fi
