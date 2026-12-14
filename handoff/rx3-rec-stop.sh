#!/bin/bash
# Stop the player's recorder, if it runs, and wait until its file is closed: killed while it writes, it would lose the
# end and leave the file as RECTMP.WAV. Called before every stop of the player (rx3-stop.sh; pc/run.sh). RX3_ROOT: the chroot.
REC=$RX3_ROOT/tmp/rx3-rec                  # "1" while it records (control-shim.c)
grep -qx 1 "$REC" 2>/dev/null || exit 0
timeout 2 python3 "$(dirname "$(readlink -f "$0")")/rx3-control.py" press 0xFFFB 0
for i in {1..100}; do grep -qx 1 "$REC" 2>/dev/null || exit 0; sleep 0.1; done
echo "the recording did not stop in 10 s" >&2
