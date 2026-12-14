#!/bin/bash
# handoff/usb-attach.sh with stand-in commands: what gets mounted, and how, with RX3_USB_WRITE off and on.
# bash pc/test-usb-attach.sh
set -e
H=$(cd "$(dirname "$0")/../handoff" && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin" "$T/root/proc" "$T/root/dev" "$T/root/tmp"; : > "$T/stick.img"
stub(){ printf '#!/bin/bash\n%s\n' "$2" > "$T/bin/$1"; chmod +x "$T/bin/$1"; }
stub mount 'echo "mount $*" >> "$T/calls"; echo "${@: -1}" >> "$T/mounted"'
stub mountpoint 'grep -qx -- "${@: -1}" "$T/mounted" 2>/dev/null'
stub blkid 'case "$*" in *TYPE*) echo vfat;; *UUID*) echo ABCD;; esac'
stub systemd-run 'echo "systemd-run $*" >> "$T/calls"; echo "${@: -1}" >> "$T/mounted"'
stub systemctl :
stub umount :
attach(){ rm -f "$T/calls" "$T/mounted"
  T=$T PATH="$T/bin:$PATH" RX3_ROOT="$T/root" RX3_USB="$T/usb" RX3_SETTINGS=/dev/null RX3_USB_WRITE=$1 \
    bash "$H/usb-attach.sh" "$T/stick.img" usb1 >/dev/null; }
attach 0
grep -q '^mount -o ro,nosuid,nodev,loop' "$T/calls" && grep -q fuse-overlayfs "$T/calls"
! grep -qE 'rw,|--bind' "$T/calls"
attach 1
grep -q '^mount -o rw,nosuid,nodev,loop,iocharset=utf8,flush' "$T/calls" && grep -q '^mount --bind .*/usb1/lower .*/media/usb1/sda1$' "$T/calls"
! grep -q fuse-overlayfs "$T/calls"
echo "test-usb-attach: ok"
