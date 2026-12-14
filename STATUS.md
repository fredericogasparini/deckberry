# Status — 2026-12-08

What works, what is unfinished, and what has not been tried. Controls are listed in [`KEYMAP.md`](KEYMAP.md);
planned work is in [`ROADMAP.md`](ROADMAP.md); the technical detail behind each item is in
`handoff/PI-SETUP-NOTES.md`; the fork's changes, one by one, are in [`docs/CHANGES.md`](docs/CHANGES.md).

There are two levels of testing here:

- **This fork** was tested in the PC emulator (`pc/run.sh`, the real firmware under qemu-user) with a real controller
  and a fake 1024x600 touch panel. It has **not been run on a Pi yet**.
- **Upstream** (mikayla-fox on a Pi 4 with the original 7-inch DSI panel, mutlisensor on a Pi 5 with Touch Display 2)
  verified everything under "Verified on hardware by upstream". This fork keeps that code, except where it says so.

## This fork on a Pi 4 (first install, 2026-12-11, no display yet)

Raspberry Pi 4B, Raspberry Pi OS Lite 64-bit (kernel 6.18), the same player code as this repository's first commit,
powered by a 5 V 3 A USB-C phone charger. No panel yet: the screen was watched and touched from the PC with
`pc/pi-view.sh`.

- `install-rx3.sh --update` and the `rx3` service: the player starts at boot, without a display too (the presenter
  waits for one).
- The controller (`flx4`) plugged in after boot: the service restarts with the sound on it and the controller bridge
  starts (jog scale 0.729, auto). A USB stick with an exported library mounts as USB1 and the library opens.
- Two decks playing with the RMX on: the firmware draws 49 changed frames a second, the player takes 87% of one core
  (the whole Pi about 35% busy), the SoC at 49 C at 1500 MHz, and `get_throttled` 0x0 (no under-voltage with that
  charger, the controller and the stick).
- The project's logo on the empty deck screen (`replace-logo.py` on the installed player, 2026-12-12).
- Not yet: the presenter, the touch buttons and the touch panel (no display), the sound itself (heard by a person on
  the controller), a long session's heat.

## This fork: tested in the emulator, not yet on a Pi

**Display and touch**
- The project's logo on the empty deck screen (the 492x70 image). The 560x92 one is replaced too, but the screen that
  shows it was not looked for.
- 1024x600 with `RX3_FIT=fit`: the firmware picture at 960x600 on the left, the 64 px side column on the right.
- `RX3_FILTER=area-sharp`: sharper text and waveforms than bilinear (measured 13.9 against 11.5 at 1024x600).
- Side column: SOURCE, BROWSE, TAG LIST, PLAYLIST, SEARCH, MENU, with the current screen's
  button lit, including after coming back from SOURCE.
- 1280x800 (no side column): the top bar (SOURCE, BROWSE, TAG LIST, PLAYLIST, SEARCH, MENU gear) in the same place on
  every screen, checked on deck, browse, SEARCH, SOURCE, UTILITY and SHORTCUT, each button hit; the status strip
  along the bottom (with `RX3_STATUS_TEST=audio`).
- SETTINGS (MENU held): opened and used by hand in the emulator, with Shortcut and Firmware settings. That found a tap on
  MENU no longer reaching the player, and wrong screens after going to Shortcut or Firmware settings twice; both were
  changed, and the maintainer confirmed by hand in the emulator (2026-12-13) going to Shortcut and Firmware settings and
  back, and RESTART bringing the player up again; `pc/test-touch-settings.py` covers opening, choices,
  scrolling, DISCARD, the holds, what is saved, going to and from those screens. The list was drawn at 1024x600 and
  800x480. The temperature, CPU and RAM blocks on top, the About window and Crossfader curve were only drawn or
  driven by the test, with the PC's own values; the curve was not heard. Save logs to USB was used by hand in
  the emulator, where it writes into the stick's folder, and tested on a simulated FAT stick in a container (a file open on
  it, a full stick, no stick). Not on a Pi yet.
- VINYL / SLIP / Q in each deck's title bar, lit from the firmware's LEDs.
- The effects panel on the deck screen: BEAT FX, blue while on, and the selected COLOR FX, blue while on.
- EJECT USBn on SOURCE (hold 2 s): drawn and timed. Not tried with a real stick
  removal.
- Multitouch USB panel (type B, 0..4095) and single-touch panels, as faked by the emulator.

**Controller**
- SHIFT + jog: SEARCH ◀◀ / ▶▶.
- SHIFT + 1/2X / 2X: CUE/LOOP DELETE / MEMORY (MEMORY stores the CUE point).
- SMART CFX on/off with its light; SHIFT + SMART CFX cycles the effects.
- SHIFT + BEAT ▶ / ◀: TAP / AUTO.
- SMART FADER: crossfader THRU ↔ curve 2, with its light. The keys reach the firmware; the sound was not checked.
- Lights with the library software's timing (loops, loop adjust, paused CUE).
- The "track loaded" wave on the pads when a deck finishes loading (also when replacing a track).
- Level meters: hold the peak and light like the library software (compared side by side with the same track).
- QUANTIZE on at start on both decks.
- SEARCH ignores accents (NINO finds NIÑO).
- BROWSE push in a list of tracks goes back a level. SHIFT + LOAD (deck 2) back to the decks: its MIDI note was read
  from the controller log, the behaviour itself **not yet tried**.
- Labels in Liberation Sans, sized like the firmware's own.
- Jog scaled to the player's jog size (0.73 for `flx4`): pitch bend and scratch felt right with the controller.
- Jog dead zone: lifting or shaking the controller no longer nudges the decks; scratch and pitch bend still respond.
  The fix that keeps a slow pitch-bend nudge smooth (the zone stays open until the wheel rests) is checked only in a
  simulation of the tick timing so far, not with the controller.
- The TEMPO fader moves in whole BPM.
- The status badge in the side column (shown with `RX3_STATUS_TEST`; the real temperature, throttling and
  under-voltage readings need a Pi).
- Unplugging and replugging the controller keeps the crossfader curve, the pad modes and the chosen effects (several
  replugs in a row).

**RMX** (`handoff/rmx/`)
- In the emulator, with the build before the clean-up: the RMX tab and row, the rolls and sounds on the master, KEY
  by dragging (and a tap back to 0), the 65 px X-PAD, the MIC LEVEL knob as its level.
- AUTO tempo from the MASTER deck (2026-12-14): PC tests only (`pc/test-tempo.c`, `pc/test-rmx.c`) and a recording
  from the emulator. **Not tried in the player yet**: a build-up with the RMX on, a mix from one deck to the other, and a
  track without a BPM (the number blinks). The steadier beat grid (rolls and OVERDUB) too: measured on that recording, not heard.
- The cleaned-up library in the repository: loads in the emulator (sounds, artwork, AUX on PORTABLE, the RMX tab),
  with the audio thread well inside its budget under qemu. The row as it is now (OD, the second page's QUANTIZE on/off,
  + / - repeating while held, `>`) was tried there too.
- Not yet on a Pi: its CPU on the audio thread, and the sound through the controller.

**Emulator sound (development only)**
- Master and headphones play on the controller plugged into the PC, in real time with no underruns, clicks or echo, about
  20 ms behind (checked by ear after the block-for-block pairing).
- A 2-hour emulator session with sound: the player's memory stayed at 381-382 MB, no audio stop, no underrun. CPU
  numbers under qemu say nothing about a Pi; the multi-hour soak there is still to do.

## Verified on hardware by upstream

**System**
- The real player firmware (1.19) runs in its chroot and draws its own UI; starts at boot (`rx3` service).
- Start-up: player at ~22 s after power-on, controls live at ~26 s, both USB sticks at ~30 s (Pi 5). A controller
  that comes up wedged at power-on is revived by cutting USB power once, straight away.
- `install-rx3.sh --fresh` / `--update` on a Pi 4 and a Pi 5; `handoff/install.sh doctor` checks prerequisites,
  `install.sh clean` removes the install.
- Clean exit: ESC (held 1 s) or Ctrl+C on a USB keyboard stops the player and hands the screen back to the
  console; F5 restarts it, F12 writes a diagnostic snapshot.
- Watchdog: if the player exits, or the firmware's audio thread stops writing, the player is restarted within
  ~15 s (`RX3_AUTO_RESTART`, default on; logged to `rx3-watchdog.log`).
- `/dev/gpiodrv` (written constantly by the firmware) lives in RAM, not on the SD card.

**Display and touch**
- Original 7-inch DSI panel on a Pi 4; Touch Display 2 on a Pi 5 (rotation 270 for the tested mounting).
- Touch on the firmware's own UI works everywhere, including the native SEARCH keyboard.
- No tearing on the zoomed waveform; only finished frames are shown and only changed parts redrawn. DRM vertical
  blank timing, with a timer fallback.
- LCD BRIGHTNESS in the SHORTCUT menu sets the physical backlight.
- USB mouse works as a pointer when there is no touch panel.

**USB media**
- Two sticks as USB1 and USB2 through a copy-on-write overlay, so the sticks themselves are never written (unless *Save cues to USB* is on).
- Hot-plug, USB STOP (hold), physical removal and re-insert, all without a restart.
- Library browsing (exported library), track load, playback on both decks, waveforms, BPM, hot cues.
- FAT sticks with non-ASCII file names (curly quotes, accents) load (no more E-8306 NO FILE).

**Audio**
- Through the controller: master on 1/2, headphones on 3/4, both at unity gain.
- Deck 1 → CH1, deck 2 → CH2.
- Unplugging the controller mid-set keeps the decks playing silently in time; plugging it back in restores audio and
  controls within seconds with the same tracks loaded.
- Hot cue: command to sound in 1.4–5 ms; output buffer 2 × 128 frames at 44.1 kHz.

**Controllers (`flx4` and `ddj400`)**
- Every deck, mixer, browse, pad and Beat FX control in [`KEYMAP.md`](KEYMAP.md) that is not marked "(fork)",
  including the browse knob (on the deck screen it opens the library; elsewhere it selects, respecting focus).
- The player's pad banks on both decks (Hot Cue ↔ Gate Cue, Slip Loop ↔ Release FX, Beat Jump ↔ Beat Jump 2,
  Beat Loop ↔ Beat Loop 2), with pad lights from the firmware.
- Hold LOOP IN for a four-beat loop; 4 BEAT/EXIT exits or resumes it.
- Loop adjust: during a loop, LOOP IN or LOOP OUT enters the player's in/out adjust; turn the jog, press again.
- `ddj400` with USB ID `2b73:0026`: boot, reconnect and controller operation.
- Vendor keep-alive, so the controller never stops sending MIDI or mutes itself.

**Heat and power**
- CPU capped at 2.0 GHz while the player runs (`RX3_CPU_MAX_MHZ`); static screens redraw at 20 fps
  (`RX3_FW_IDLE_FPS`). Pi 5 core power playing: 2.58 W → 2.06 W (1.61 W with the optional `RX3_FW_FPS=30`).
  Idle ~1.3 W.
- The presenter logs the SoC temperature once a minute and flags throttling.

## Changed by this fork (upstream's tested behaviour no longer applies)

- The top button row (SOURCE · BROWSE · USB1 · USB2 · SEARCH · POWER) and the 7-inch sidebar are replaced by the
  side column and the in-picture buttons. With `RX3_FIT` unset the picture still fills the panel.
- QUANTIZE starts **on** (upstream: off).
- The crossfader starts on **THRU** and SMART FADER switches it on (upstream: always A/B).
- SMART CFX turns the effect on/off; SHIFT + SMART CFX cycles (upstream: SMART CFX cycled).
- SHIFT + jog is SEARCH (upstream: fast search ×10); SHIFT + 1/2X / 2X are DELETE / MEMORY (upstream: search).
- The level meters use the fork's peak hold and LED thresholds.
- The firmware draws at 16 bpp, its stock depth (upstream: 32). `RX3_FW_BPP=32` restores it.
- Static screens redraw at 10 fps (`RX3_FW_IDLE_FPS`; upstream: 20).
- The TEMPO fader moves in whole BPM (`RX3_TEMPO_WHOLE_BPM=0`: the firmware's fine steps, as upstream).
- The logs live in `/run/rx3` (RAM; upstream: the home directory), the system journal is kept in RAM, and
  `rx3-controller.log` no longer logs every MIDI message (`RX3_BRIDGE_LOG=1` brings that back).

## Still to check on a Pi

- Master recording (SETTINGS): in the emulator the maintainer recorded and stopped (2026-12-14): a valid 7 min 41 s WAV
  with sound all through. It also worked on the Pi 4 (maintainer, 2026-12-14). To check: that it sounds right, the counter's new place on the deck and browse screens, a second
  recording, recording to USB2, and on a Pi a long one (dropouts) and a power cut while recording (EJECT and RESTART during one worked, maintainer), and a stick
  plugged into USB2 meanwhile. The fixes of the code review (docs/CHANGES.md) are covered by the PC tests only.
- Updated on the Pi 4 on 2026-12-14 (`install-rx3.sh --update` from a new checkout, commit 03bd07b), without a display:
  the player and the Bluetooth helper start, and SETTINGS opens and shows temperature, CPU and RAM (seen with
  `pc/pi-view.sh`). The maintainer then connected a Bluetooth sound bar from the window and it worked (the master on it).
  Master recording worked too (maintainer). Delay and dropouts over a long set are not reported yet.
- The Bluetooth speaker (SETTINGS): a sound bar worked on the Pi (above), the rest of this list is open; on the PC there is `pc/test-bt.py` with a
  stand-in `bluetoothctl`, the window drawn at 1024x600 and its touch test. On the Pi: `./install.sh deps` brings
  BlueALSA, search and pair, hear the master, headphones still on the controller, the delay, clicks and dropouts with
  both decks playing (and with Wi-Fi on), switching the speaker off and on, reconnecting after a reboot, DISCONNECT, and
  Bluetooth going off when the window is closed with nothing connected. On the PC the maintainer paired and connected
  Bluetooth earbuds (2026-12-13); the sound on them was not reported.
- 1024x600 HDMI with USB touch: EDID, `--display hdmi` and the touch axes.
- The presenter's CPU at 60 fps on a Pi 4 with the default bilinear filter (`area-sharp` is sharper, at about 4x the cost).
- The controller bridge getting every `RX3_*` setting (RMX off, `RX3_CONTROLLER`).
- `install-rx3.sh --update` rebuilding the player, shim and RMX (`build-player.sh`).
- The presenter as the `rx3-present` unit: start, restart (the picture stays), stop, and coming back after `kill -SEGV`.
- Sticks: attached at start-up and on hot-plug (one with an EFI partition too), old `cow-*` folders removed, Save logs.
- The new RMX row (in the emulator first): the cells draw and answer to touch, the two stacked pairs are easy to hit.
- The effects panel: the values of every BEAT FX (reverb and pitch show %), and taps on the name, CH and QUANTIZE.
- *Save cues to USB* (`RX3_USB_WRITE=1`): tested with stand-in mount commands only. Try with a spare stick: cues, EJECT,
  then open the stick in the library software.
- SETTINGS: RESTART and Turn off; and EJECT with a real stick.
- The crossfader sound in THRU and on curve 2, and the level meters next to the library software on the real audio path.
- `install-rx3.sh` with the fork's `--fit` and `--filter` options.
- The CPU saving of drawing at 16 bpp (`RX3_FW_BPP`), and that the picture has no 16-bit artifacts on the panel.
- The SD changes: logs in `/run/rx3`, the journal in RAM, the player log cap, and the watchdog reading
  `/tmp/rx3-audio` (only shell and Python syntax were checked; the cap was tried with a test pipe on the PC).

## Known issues

- **Heat without a fan**: in a closed pod during a heat wave a Pi 5 reached 85 °C and throttled to 1.5 GHz. A fan or
  the official Active Cooler is still recommended.
- **Audio crash loop (seen once upstream)**: the firmware's audio thread got stuck in its beat-sync code and all
  sound stopped until a restart. Not reproduced since; the player log says "audio thread has stopped writing" if it
  happens, and the watchdog restarts the player.
- **Device names on the SOURCE screen**: the firmware reads each stick's label but its SOURCE screen draws the slot
  name (USB1/USB2) regardless.

## Not yet tried by a person

MIC and AUX inputs, player network link / export features, multi-hour sessions, the `grv6` and `flx6` profiles.
