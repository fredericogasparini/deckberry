#!/bin/bash
# Copy the logs to the USB stick: SETTINGS, "Save logs to USB". Run as root by rx3-priv.sh; by hand: sudo ./rx3-save-logs.sh
# They go to a new folder, deckberry-logs/<date>/, on the first stick that takes them. This is the only thing here that
# writes to a stick itself (unless RX3_USB_WRITE=1, usb-attach.sh). A read-only stick is made writable for these few
# seconds, nothing already on it is touched, and then it is read-only again.
# The result goes to <chroot>/tmp/rx3-save-logs for the touch bridge to show (at most 11 characters).
# RX3_SAVE_TO=DIR: write there and mount nothing (pc/run.sh; empty: no stick).
. "$(dirname "$(readlink -f "$0")")/rx3-env.sh"
MAX_MB=5                                # of each log: its last part
RESULT=$RX3_ROOT/tmp/rx3-save-logs
say(){                                  # a new file moved into place: the player can write to this directory too
  local t; t=$(mktemp "$RX3_ROOT/tmp/rx3-save-logs.XXXXXX") || return
  printf '%s\n' "$1" > "$t"; chmod 644 "$t"; mv -fT "$t" "$RESULT"; }
collect(){                              # into the directory $1; fails if anything could not be written
  local d=$1 f
  for f in "$RX3_LOGDIR"/*.log; do
    [ -f "$f" ] || continue
    tail -c ${MAX_MB}M "$f" > "$d/$(basename "$f")" || return 1
  done
  for f in "$RX3_HOME"/rx3.conf "$RX3_HOME"/rx3-display.conf "$RX3_SETTINGS"; do
    [ ! -f "$f" ] || cat "$f" > "$d/$(basename "$f")" || return 1
  done
  {
    echo "saved: $(date '+%F %T')"
    echo "deckberry: $(git -c safe.directory='*' -C "$RX3_HOME" log -1 --date=short --format='%cd (%h)' 2>/dev/null)"
    echo "board: $(tr -d '\0' < /proc/device-tree/model 2>/dev/null)"; uname -a; uptime
    echo "temperature: $(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null)"
    echo "throttled: $(cat /sys/devices/platform/soc/soc:firmware/get_throttled 2>/dev/null)"
    echo; free -m; echo; df -h; echo; cat /proc/asound/cards; echo; lsusb 2>/dev/null
    echo; ps -eo pid,user,pcpu,pmem,etime,args --sort=-pcpu | head -25
  } > "$d/system.txt" 2>/dev/null
  [ -s "$d/system.txt" ] || return 1
  [ -n "${RX3_SAVE_TO+x}" ] || journalctl -b --no-hostname -o short-precise -n 5000 > "$d/journal.txt" 2>/dev/null || return 1
}
save_to(){                              # $1: the top of a stick that can be written
  local d n=1
  [ ! -L "$1/deckberry-logs" ] || return 1     # a link on the stick would send root's writes elsewhere
  d=$1/deckberry-logs/$(date '+%F_%H%M%S'); while [ -e "$d" ]; do n=$((n + 1)); d=${d%%~*}~$n; done
  mkdir -p "$d" 2>/dev/null && collect "$d" && sync -f "$d" && [ -s "$d/system.txt" ]; }

if [ -n "${RX3_SAVE_TO+x}" ]; then
  [ -n "$RX3_SAVE_TO" ] || { say "NO STICK"; exit 1; }
  say SAVING; save_to "$RX3_SAVE_TO" && { say "SAVED"; exit 0; }; say FAILED; exit 1
fi
exec 8>/run/rx3-save-logs.lock; flock -n 8 || exit 0        # a second press while it works
say SAVING
exec 9>/run/rx3-usb.lock; flock -w 20 9 || { say FAILED; exit 1; }       # not while a stick comes or goes (usb-hotplug.sh)
found=0
for port in usb1 usb2; do
  top=$RX3_USB/$port/lower
  mountpoint -q "$top" || continue
  found=1
  if findmnt -n -o OPTIONS "$top" | grep -q '^rw'; then        # RX3_USB_WRITE=1: leave it as it is
    ok=0; save_to "$top" && ok=1; sync -f "$top"
  else
    trap 'mount -o remount,ro "$top"' EXIT; trap 'exit 1' TERM INT HUP
    ok=0; mount -o remount,rw "$top" 2>/dev/null && save_to "$top" && ok=1
    sync -f "$top"; mount -o remount,ro "$top" || logger -t rx3 "save logs: $port could not be made read-only again"
    trap - EXIT
  fi
  if [ $ok = 1 ]; then say "SAVED ${port^^}"; logger -t rx3 "logs saved to $port"; exit 0; fi
  logger -t rx3 "save logs: $port did not take them"
done
[ $found = 1 ] && say FAILED || say "NO STICK"
exit 1
