#!/bin/sh
# pi-view.sh -- see and touch a headless Pi's screen from the PC (PC only; no display needed on the Pi).
#
#   sh pc/pi-view.sh [user@host] [WxH]       (default admin@pi.local 1024x600; needs passwordless SSH)
#
# On the Pi it runs the installed presenter and a second touch bridge on a virtual panel (pc/pcfake.c, built in /tmp),
# so the window shows the whole interface, not only the firmware's picture. The panel is streamed over SSH, a few
# frames a second, into a local file that pc/viewer.py shows. A click in the window is a touch on that panel.
# Close the window or press Ctrl-C to stop; the two helpers on the Pi stop with it. Nothing is installed there.
# The install it uses is the one the rx3 service starts.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
PI=${1:-admin@pi.local}
SIZE=${2:-1024x600}
W=${SIZE%x*}; HH=${SIZE#*x}
FRAME=$((W * HH * 4))
R='D=/tmp/rx3-view-$(id -u)'
pi() { ssh -o BatchMode=yes "$PI" "$R; $1"; }
DIR=$(mktemp -d "${TMPDIR:-/tmp}/rx3-pi-view.XXXXXX")
OUT=$DIR/screen.fb
TOUCH=$DIR/touch.fifo
trap 'rm -rf "$DIR"' EXIT
head -c "$FRAME" /dev/zero >"$OUT"
mkfifo -m 600 "$TOUCH"
pi 'rm -rf "$D"; mkdir -m 700 "$D"; mkfifo -m 600 "$D/touch.fifo"'
pi "cat >\$D/pcfake.c && gcc -O2 -shared -fPIC -DPANEL_W=$W -DPANEL_H=$HH -o \$D/pcfake.so \$D/pcfake.c -ldl" <"$HERE/pcfake.c"
pi 'H=$(systemctl show -p ExecStart rx3 | grep -o "/[^ ;]*/rx3-start.sh" | head -n 1); . "${H%/*}/rx3-env.sh"
    truncate -s '"$FRAME"' "$D/panel.fb"
    export RX3_FB="$D/panel.fb" RX3_ROTATE=0 RX3_FIT=fit PCFAKE_TOUCH=mt FAKEFB_PATH="$D/panel.fb"
    LD_PRELOAD="$D/pcfake.so" "$RX3_BINDIR/rx3-fb-present" "$RX3_ROOT/dev/fb0" "$D/panel.fb" >"$D/present.log" 2>&1 </dev/null &
    P=$!
    LD_PRELOAD="$D/pcfake.so" FAKETOUCH_DEV="$D/touch.fifo" "$RX3_BINDIR/rx3-touch-bridge" \
        "$D/touch.fifo" "$RX3_ROOT/dev/tsc2007_2-0048" >"$D/touch.log" 2>&1 </dev/null &
    T=$!
    trap "kill $P $T 2>/dev/null" EXIT
    while kill -0 $P 2>/dev/null; do dd if="$D/panel.fb" bs='"$FRAME"' count=1 2>/dev/null || exit; sleep 0.2; done
    cat "$D/present.log" >&2' |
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
pi 'cat >"$D/touch.fifo"' <"$TOUCH" &
TAPS=$!
trap 'kill $FEED $TAPS 2>/dev/null; rm -rf "$DIR"' EXIT INT TERM
PCFAKE_TOUCH=mt python3 -I "$HERE/viewer.py" "$OUT" "$W" "$HH" "$FEED" "$TOUCH"
