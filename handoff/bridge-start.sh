#!/bin/bash
# Start the controller MIDI bridge as its own unit (idempotent). Called by rx3-start.sh, and by
# controller-hotplug.sh when the controller is plugged back in: the bridge exits when its MIDI device disappears,
# while the player itself keeps running and reconnects its audio (fbshim.c).
. "$(dirname "$(readlink -f "$0")")/rx3-env.sh"
systemctl is-active -q rx3-bridge.service && exit 0
systemctl reset-failed rx3-bridge.service 2>/dev/null
# A systemd-run unit inherits nothing: pass every RX3_* setting, exported by rx3-env.sh or only set in rx3.conf.
ENVS=()
for v in $(compgen -v RX3_); do ENVS+=(-E "$v=${!v}"); done
# Restart=: a crash mid-set brings it back (it carries on from its saved state); with no controller it gives up after
# five tries, and controller-hotplug.sh starts it again.
exec systemd-run --quiet --unit=rx3-bridge --collect -p Restart=on-failure -p User="$RX3_USER" -p WorkingDirectory="$RX3_HOME" \
  -p StandardOutput=append:"$RX3_LOGDIR/rx3-controller.log" -p StandardError=append:"$RX3_LOGDIR/rx3-controller.log" \
  "${ENVS[@]}" /usr/bin/python3 "$RX3_HOME/controller-bridge.py"
