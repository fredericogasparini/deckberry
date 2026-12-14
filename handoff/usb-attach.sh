#!/bin/bash
# Present a block device or image to the player as USB1/USB2 (runs as root): through a copy-on-write overlay, so the
# stick is never written, or with RX3_USB_WRITE=1 the stick itself, writable, as a real player uses it.
# usage: usb-attach.sh <device-or-image> [usb1|usb2]
# The mountpoint uses the real partition name (/media/usb1/sda1, /media/usb2/sdb1 ...) and a matching block node is
# created in the chroot's /dev, because the firmware probes /dev/<basename of mount path> with libblkid.
set -e
. "$(dirname "$(readlink -f "$0")")/rx3-env.sh"
SRC=$1; PORT=${2:-usb1}; R=$RX3_ROOT; H=$RX3_HOME
PART=sda1; [ -b "$SRC" ] && PART=$(basename "$SRC")
MP=$R/media/$PORT/$PART
# Key overlays by USB identity and export contents so a new export cannot be masked by an old overlay.
KEY=$(blkid -s UUID -o value "$SRC" 2>/dev/null); KEY=${KEY:-$(basename "$SRC")}
LOWER=$RX3_USB/$PORT/lower
mkdir -p "$LOWER" "$MP"
for old in $R/media/$PORT/*; do mountpoint -q "$old" && umount -l "$old"; done
mountpoint -q $LOWER && umount -l $LOWER
UNIT=rx3-overlay-$PORT   # an overlay left from before holds the stick read-only
systemctl stop $UNIT.service 2>/dev/null || true; systemctl reset-failed $UNIT.service 2>/dev/null || true
OPT="nosuid,nodev"; [ -f "$SRC" ] && OPT="$OPT,loop"
# FAT stores long names in UTF-16; without iocharset=utf8 the kernel shows anything non-ASCII as "?", and the
# firmware (which asks for UTF-8 paths) reports E-8306 NO FILE for tracks such as "Beto’s Horns".
RW=
if [ "$(blkid -s TYPE -o value "$SRC" 2>/dev/null)" = vfat ]; then
  OPT="$OPT,iocharset=utf8"; RW=,flush   # flush: cues reach a stick soon after
fi
attach_lower(){ mount -o $1,uid=$RX3_UID,gid=$RX3_UID "$SRC" $LOWER 2>/dev/null || mount -o $1 "$SRC" $LOWER; }
# Writable only if the player can really write there: a write-protected or damaged stick, or one whose files belong to
# someone else (ext4), is used read-only through the overlay, as with RX3_USB_WRITE=0.
WRITE=0
if [ "$RX3_USB_WRITE" = 1 ]; then
  DB=$LOWER/PIONEER/rekordbox/export.pdb
  if attach_lower "rw,noatime,$OPT$RW" &&
     setpriv --reuid=$RX3_UID --regid=$RX3_UID --clear-groups sh -c '[ -w "$1" ] && { [ ! -e "$2" ] || [ -w "$2" ]; }' sh "$LOWER" "$DB"; then
    WRITE=1
  else
    logger -t rx3 "$PORT: $SRC cannot be written by the player; using it read-only"
    if mountpoint -q $LOWER; then umount $LOWER || umount -l $LOWER; fi
  fi
fi
[ $WRITE = 1 ] || attach_lower "ro,$OPT"
if [ $WRITE = 1 ]; then
  # No overlay: cues and analysis land on the stick. Edits kept on the card from before stay there, unused.
  mount --bind $LOWER $MP
  HOW="stick mounted writable at $MP ($SRC)"
else
# Use the physical USB's databases to identify this export.
EXPORT_HASH=$(
  set -o pipefail
  {
    for name in export.pdb exportExt.pdb exportLibrary.db; do
      db="$LOWER/PIONEER/rekordbox/$name"
      if [ -f "$db" ]; then
        sha256sum -- "$db" || exit 1
      else
        printf 'missing %s\n' "$name"
      fi
    done
  } | sha256sum
)
EXPORT_HASH=${EXPORT_HASH%% *}
COW="$RX3_USB/$PORT/cow-$KEY-$EXPORT_HASH"
UPPER="$COW/upper"
WORK="$COW/work"
mkdir -p "$UPPER" "$WORK"; touch "$COW"
chown "$RX3_UID:$RX3_UID" "$UPPER" "$WORK"
# Kernel overlayfs rejects case-insensitive (FAT) lower layers, so use fuse-overlayfs for the copy-on-write view.
# fuse-overlayfs daemonises into the caller's cgroup, and systemd tears that cgroup down when a udev-spawned helper
# exits (the overlay vanished 0.1 s after every hot-plug attach), so run it as its own transient unit instead.
# Every new export of a stick gets its own layers: keep this one and the one before, or the card fills up.
ls -dt -- "$RX3_USB/$PORT/cow-$KEY-"* | tail -n +3 | while IFS= read -r old; do rm -rf -- "$old"; done
systemd-run --quiet --unit=$UNIT --collect -- fuse-overlayfs -f -o lowerdir=$LOWER,upperdir=$UPPER,workdir=$WORK,allow_other,squash_to_uid=$RX3_UID,squash_to_gid=$RX3_UID $MP
for i in $(seq 1 50); do mountpoint -q $MP && break; sleep 0.1; done
mountpoint -q $MP || { echo "overlay for $PORT failed:"; journalctl -u $UNIT --no-pager | tail -5; exit 1; }
HOW="overlay mounted at $MP (lower=$SRC ro, upper=$UPPER, unit $UNIT)"
fi
# Read-only block node for the firmware's libblkid probe (volume label / fs type); group 44 = the player's gid.
if [ -b "$SRC" ]; then rm -f $R/dev/$PART; mknod $R/dev/$PART b 0x$(stat -c %t "$SRC") 0x$(stat -c %T "$SRC"); chown root:44 $R/dev/$PART; chmod 640 $R/dev/$PART; fi
$H/rx3-mtab.sh
# The stick's volume label, shown on the sidebar's USB STOP button (the firmware's SOURCE screen shows slot names only).
mkdir -p $R/tmp/rx3-labels; chmod 755 $R/tmp/rx3-labels
LABEL=$(blkid -s LABEL -o value "$SRC" 2>/dev/null); [ -n "$LABEL" ] || LABEL=$(basename "$SRC")
printf '%s\n' "$LABEL" > $R/tmp/rx3-labels/$PORT; chmod 644 $R/tmp/rx3-labels/$PORT
# Says that what the player writes reaches the stick: without it, SETTINGS does not offer to record there.
rm -f $R/tmp/rx3-labels/$PORT.rw; [ $WRITE = 0 ] || : > $R/tmp/rx3-labels/$PORT.rw
echo "$HOW"
