#!/bin/sh
# pi-view.sh -- see and touch a headless Pi's player screen from the PC (PC only; no display needed on the Pi).
#
#   sh pc/pi-view.sh [user@host]        (default admin@pi.local; needs passwordless SSH)
#
# Streams the firmware's completed-frame snapshot (the chroot's dev/fb0 at offset RX3_FB_SNAP, ARGB 1280x800)
# over SSH, about 5 frames a second, into a local file that pc/viewer.py shows in a window. A click in the window is
# a touch on the Pi: viewer.py writes multitouch events to a local FIFO, they are rescaled to firmware pixels and fed
# over a second SSH connection to `rx3-touch-bridge --replay` on the Pi, which turns them into touches of the
# firmware's own panel and of the in-frame buttons (top bar, deck buttons; they are not drawn in this window, which
# shows the firmware's picture only). Close the window or press Ctrl-C to stop.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
PI=${1:-admin@pi.local}
FRAME=4096000
DIR=$(mktemp -d "${TMPDIR:-/tmp}/rx3-pi-view.XXXXXX")
OUT=$DIR/screen.fb
TOUCH=$DIR/touch.fifo
head -c "$FRAME" /dev/zero >"$OUT"
mkfifo -m 600 "$TOUCH"
ssh -o BatchMode=yes "$PI" "while :; do dd if=\$HOME/rx3-rootfs/dev/fb0 bs=$FRAME skip=1 count=1 2>/dev/null || exit; sleep 0.2; done" |
    python3 -I -c '
import sys
out, n = sys.argv[1], int(sys.argv[2])
src = sys.stdin.buffer
with open(out, "r+b") as f:
    while True:
        b = src.read(n)
        if len(b) < n: break
        f.seek(0); f.write(b); f.flush()
' "$OUT" "$FRAME" &
FEED=$!
# Touches: struct input_event (24 bytes on x86-64 and aarch64 alike); ABS_MT_POSITION_X/Y from 0..4095 to firmware
# pixels, which is what --replay takes.
python3 -I -c '
import struct, sys
src, dst = open(sys.argv[1], "rb", buffering=0), sys.stdout.buffer
while True:
    e = src.read(24)
    if len(e) < 24: break
    s, u, t, c, v = struct.unpack("<qqHHi", e)
    if t == 3 and c == 0x35: v = v * 1280 // 4096
    if t == 3 and c == 0x36: v = v * 800 // 4096
    dst.write(struct.pack("<qqHHi", s, u, t, c, v)); dst.flush()
' "$TOUCH" | ssh -o BatchMode=yes "$PI" '$HOME/rx3-touch-bridge --replay $HOME/rx3-rootfs/dev/tsc2007_2-0048' &
TAPS=$!
trap 'kill $FEED $TAPS 2>/dev/null; rm -rf "$DIR"' EXIT INT TERM
PCFAKE_TOUCH=mt python3 -I "$HERE/viewer.py" "$OUT" 1280 800 "$FEED" "$TOUCH"
