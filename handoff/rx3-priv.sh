#!/bin/bash
# Root helper for the chroot player. On USB STOP the firmware unmounts /media/usbN/<part> itself, but it runs
# unprivileged here (EPERM, then it retries every 10 s and finally shows E-8307), so fbshim.so forwards the request
# over the /dev/rx3-priv FIFO and this loop performs the unmount. Started by rx3-start.sh as unit rx3-priv.
. "$(dirname "$(readlink -f "$0")")/rx3-env.sh"
R=$RX3_ROOT; H=$RX3_HOME; F=$R/dev/rx3-priv
[ -p $F ] || mkfifo $F; chmod 622 $F; chown root:root $F      # firmware writes, only root reads
exec 3<>$F
while read -r cmd arg <&3; do
  case "$cmd" in
    umount)
      [[ $arg =~ ^/media/usb[12]/[A-Za-z0-9]+$ ]] || continue
      port=${arg#/media/}; low=$RX3_USB/${port%%/*}/lower
      sync -f "$low"                       # this stick only: the other one may be slow
      if mountpoint -q "$R$arg"; then umount "$R$arg" 2>/dev/null || umount -l "$R$arg"; fi
      # A writable stick (RX3_USB_WRITE=1) is flushed and marked clean here, so it can be pulled out.
      # A file still open keeps it busy for a moment.
      for i in {1..20}; do mount -o remount,ro "$low" 2>/dev/null && break; sleep 0.25; done
      findmnt -no OPTIONS "$low" | grep -q '^ro' || logger -t rx3 "$arg: the stick is still writable, a file on it is open"
      $H/rx3-mtab.sh; logger -t rx3 "firmware unmounted $arg (USB STOP)" ;;
    brightness)
      [[ $arg =~ ^[1-5]$ ]] || continue
      devices=(/sys/class/backlight/*/brightness)
      [[ ${#devices[@]} -eq 1 && -w ${devices[0]} ]] || continue
      maximum=$(cat "${devices[0]%/brightness}/max_brightness")
      [[ $maximum =~ ^[1-9][0-9]{0,5}$ ]] || continue
      # Keep the lowest setting visible and allow full brightness at level 5.
      percentages=(20 35 50 75 100)
      level=$(( (maximum * percentages[arg-1] + 99) / 100 ))
      printf '%s\n' "$level" > "${devices[0]}"
      ;;
    poweroff)
      # Only the host touch bridge requests this after a continuous 3-second hold (SETTINGS, Turn off).
      logger -t rx3 "SETTINGS, Turn off: shutting down the Raspberry Pi"
      systemctl poweroff --no-block ;;
    logs)
      # SETTINGS, Save logs to USB. On its own, so an unmount the player asks for does not wait for it.
      "$H/rx3-save-logs.sh" 3<&- & ;;
    restart)
      # The same, after a 2-second hold on RESTART. The restart stops this helper too; rx3-start.sh starts it again.
      logger -t rx3 "SETTINGS: restarting the player"
      systemctl restart rx3 --no-block ;;
  esac
done
