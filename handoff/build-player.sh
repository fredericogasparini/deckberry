#!/bin/bash
# Build what goes into the chroot from this repository: the patched player, the shim, the RMX and directfbrc. Called by
# build-rootfs.sh (new chroot) and by install.sh (update). It reads only the chroot's own copy of the firmware, so an
# update from a new checkout works. Files the running player has mapped are written aside and renamed.
set -euo pipefail
. "$(dirname "$(readlink -f "$0")")/rx3-env.sh"
H=$RX3_HOME; R=$RX3_ROOT
cc(){ arm-linux-gnueabi-gcc -march=armv7-a -mfpu=neon -mfloat-abi=softfp -shared -fPIC -O2 -fomit-frame-pointer -fno-builtin -nostdlib "$@"; }
cd "$H"
echo "== patched player"
mkdir -p pi-runtime
cp -f "$R/root/pdj/rbp" pi-runtime/rbp
python3 patch-player.py
cp -f rbp-pi "$R/root/pdj/rbp-pi.new"; chmod 755 "$R/root/pdj/rbp-pi.new"
echo "== shim"
cc -o "$R/lib/fbshim.so.new" fbshim.c control-shim.c
echo "== RMX (rmx/README.md): librx3_rmx.so, its artwork (from the player's own imagedata.dat) and its drum sounds"
cc -std=gnu11 -fvisibility=hidden -Wall -Wextra -Wno-unused-parameter -o "$R/lib/librx3_rmx.so.new" \
  rmx/core/rx3_hooks.c rmx/core/rx3_input.c rmx/core/rx3_audio.c rmx/core/rx3_screen.c rmx/roll/rx3_rmx.c -lgcc
mkdir -p "$R/root/pdj/rmx"
python3 rmx/make-assets.py "$R/root/gui/pset/imagedata/imagedata.dat" "$R/root/pdj/rmx"
cp -f rmx/sounds/*.wav "$R/root/pdj/rmx/"
for f in root/pdj/rbp-pi lib/fbshim.so lib/librx3_rmx.so; do mv -f "$R/$f.new" "$R/$f"; done
# The depth must match the player's own layer format (patch-player.py, RX3_FW_BPP) or DirectFB refuses the layer.
if [ "${RX3_FW_BPP:-16}" = 16 ]; then DFB_DEPTH='depth=16
pixelformat=RGB16'; else DFB_DEPTH='depth=32
pixelformat=ARGB'; fi
cat > "$R/etc/directfbrc" <<DFB
system=fbdev
fbdev=/dev/fb0
no-vt
no-vt-switch
no-cursor
no-sighandler
no-deinit-check
mode=1280x800
$DFB_DEPTH
DFB
