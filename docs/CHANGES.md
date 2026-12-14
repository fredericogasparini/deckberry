# Changes in this fork

The base is mikayla-fox/Rx3-flx4-Pi4-7inch, `main` as of 2026-11-28 (the `handoff/` directory). Everything below came
after that. Unless a change says otherwise, it has been tested only in the PC emulator, not on a Pi.

## Bluetooth search: 30 s

- A search lasts 30 s instead of 12: a sound bar answered without its name at first, and only named devices are listed,
  so it did not show up (Pi 4, 2026-12-14).

## PC view of a headless Pi: the whole interface

- `pc/pi-view.sh` showed only the firmware's picture. It now runs the Pi's installed presenter and a second touch bridge
  on a virtual panel (`pc/pcfake.c`, built in the Pi's `/tmp`) and shows that: side column, SETTINGS and the rest, with
  touch. Tried on a Pi 4 without a display (2026-12-14).

## RMX: the AUTO tempo no longer drops in a build-up

With many elements at once the tempo heard fell to 3/4 of the real one or rose to 4/3 (127 read as 95, then 170, in a recorded
set), and it won over the BPM the player already knew.

- With a BPM on the MASTER deck, that is the tempo: for the number, the roll, OVERDUB and the beat grid. The music only
  gives the place of the beats.
- Without one it is measured from the music, better: each attack is compared with the 12 before it instead of 7, and only
  tempos from 90 to 180 are looked for. On that recording, at eleven speeds from 95 to 165 BPM, it makes no mistake after the
  first seconds (at its own speed it was wrong 29 % of the time). When it cannot be measured, the last tempo stays and blinks, as the original
  hardware's manual describes.
- `pc/test-tempo.c` is new: made-up grooves, build-ups and changes of song.

## RMX: rolls and OVERDUB keep steadier time

With QUANTIZE on, the strikes follow a beat grid heard in the music, also with a tempo set by hand. An off-beat sound in a busy
part moved that grid by a quarter of a beat and the strikes went after it: a snare early or late, on the Pi as in the emulator.

- The grid now earns trust as attacks agree with it, and moves to another phase only after about 4 s of better evidence.
  On a recorded set, roll strikes more than 10 ms off went from 224 to 36 of 1930. After a jump to another place of the same
  track, the beat is found again in about 4 s (it was 1 s); turning QUANTIZE off makes the strikes follow the hand only.
- OVERDUB: a hit is neither lost nor played twice when the grid moves by a few frames between two blocks.

## Code review of the latest features

Four review passes over the SETTINGS, Bluetooth, USB and recording code. Fixed:

- Recording: it went to the stick's root instead of `PIONEER REC/`; a stick plugged into USB2 meanwhile made it
  impossible to stop; EJECT of USB1 did not stop it; a cut-off recording was emptied by the next START (now kept as
  `UNFINISHED01.WAV`). Every stop of the player first waits for the file to close (`rx3-rec-stop.sh`).
- On the Pi, *Save cues to USB* was not passed to the touch bridge and the presenter: its row was blank and recording
  could not start.
- *Save cues to USB* on with a stick that cannot be written (write-protected, damaged, ext4 owned by someone else): it is
  now used read-only through the overlay, as with the setting off, instead of not working. EJECT waits for the stick to
  become read-only and syncs only that stick. `noatime` on writable sticks.
- Touch: a finger on the effects panel no longer keeps pressing the player when SETTINGS opens; if the touch panel is
  unplugged, the finger is released and the list closes; a Bluetooth tap acts on the row that was touched.
- Bluetooth: a slow answer from BlueZ no longer cuts the speaker off; *No sound* is shown when the player program ends
  by itself; repeated taps count once; speakers BlueZ has forgotten leave the list.
- Lighter on the Pi: icons are computed once (drawing the list: 2.0 to 0.14 ms on a PC), the blinking dot redraws only
  while recording, and BlueZ is asked every 5 s instead of every second while the window is closed.
- The installer goes on without the Bluetooth packages if they cannot be installed.

## Master recording (SETTINGS)

- New *Recording* section under *Bluetooth speaker*: *Recording device* (USB1 / USB2) and *Master record* (START /
  STOP, with a blinking red dot). It drives the recorder the player already has (`PIONEER REC/REC001.WAV` on the stick),
  through new control key `0xFFFB` (control-shim.c). Needs *Save cues to USB* on.
- The recording counter moved from beside INFO, where the top bar covered it at 1280x800, to after the REMAIN bar
  (patch-player.py, the x of 18 image objects). The SEARCH screen's copy stays.
- PC emulator: with *Save cues to USB* on, recordings go to `usb-rec/` on the PC, never to the stick.
- Tests: touch (device, START, STOP, failure, restart while recording) and `stick_path`. Screens drawn at 1280x800 and
  1024x600. A first recording in the emulator gave a valid WAV; **not run on a Pi yet**.

## 1024x600 HDMI panel with USB touch

- `RX3_FIT=fit` keeps the firmware's 16:10 shape instead of stretching it. If 48 px or more of width are left over
  (1024x600 leaves 64 px), the picture moves to the left edge and the spare width on the right becomes a column of
  buttons. Without `RX3_FIT`, upstream's layout is unchanged.
- Touch calibration: `RX3_TOUCH_SWAP_XY`, `RX3_TOUCH_INVERT_X`, `RX3_TOUCH_INVERT_Y`.
- Single-touch USB panels that report `BTN_LEFT` count as touches. A USB panel that marks itself as a mouse or a
  tablet but has absolute axes is now treated as a touch screen.
- Fixed: the POWER OFF button rectangle used the horizontal scale for its height too.

## Sharper scaling

- `RX3_FILTER=area` and `RX3_FILTER=area-sharp` (in `scale-kernel.h`). Both use an exact area average. `area-sharp`
  also sharpens a little with a [-a, 1+2a, -a] kernel (a = 0.15). Only the rows that change are redrawn.
- At 1024x600 in fit mode, the measured sharpness goes from 11.5 with bilinear to 13.9.
- On the PC it costs about 4x as much as bilinear. **Still to measure on the Pi.** The default is unchanged
  (bilinear).

## Touch UI (after wilfredilagan/full-touch-ui-xdj-rx3)

- Upstream's top rail is gone, so the firmware picture uses the whole panel.
- A side column has SOURCE, BROWSE, TAG LIST, PLAYLIST, SEARCH, MENU (hold it for UTILITY) and SHORTCUT. The
  button for the current screen is lit in the player's selection blue. Coming back from SOURCE lights the list
  screen you came from. If there is no spare width, the first five buttons go along the top of the picture.
- Fixed: typing on the SEARCH keyboard could turn the SEARCH button's blue off. The result count is drawn where the
  screen test looked for the grey header; it now looks in the gap between the AND icon and the recording timer.
- EJECT USBn on the SOURCE screen: hold it for 2 s. POWER OFF on the UTILITY screen: hold it for 3 s.
- VINYL, SLIP and Q (QUANTIZE) sit at the right end of each deck's title bar. Wilfred's version has MT here
  instead of Q. Each button lights from the firmware's own LED (ids 3, 11 and 12). A touch holds the deck's key.
  The buttons are drawn only where the firmware has drawn the title bar.
- The touch UI tells which screen is showing from the frame's pixels (`rx3_screen`). This was checked on
  24 screens captured from v1.19.
- QUANTIZE is on by default on both decks (`RX3_QUANTIZE=on`), on the Pi and on the PC.

## Controller

- Jog dead zone: lifting or shaking the controller rocked the platters, which sent single -1 / +1 ticks in turn and nudged
  the decks. An untouched jog (side, or top not touched) now starts a rotation only once its ticks add up to
  `RX3_JOG_DEADZONE` (default 5 of 720 per turn) in one direction, with no gap over 0.2 s; then they go out at once,
  and every tick after that until the wheel has rested for 0.2 s (so a slow pitch-bend nudge stays smooth instead of
  coming out in jumps of 5). Scratching is not affected. `RX3_JOG_SCALE` and the new setting
  are now passed to the bridge on the Pi (`bridge-start.sh`; `RX3_JOG_SCALE` was documented but never reached it).
- The lights follow the library software:
  - In a playing loop, LOOP IN and LOOP OUT blink together every 1 s, in step on both decks and with PLAY, SYNC and
    RELOOP.
  - While one end of a loop is being adjusted, only that end blinks, every 500 ms.
  - A paused CUE blinks every 500 ms.
  - BEAT FX ON/OFF stays lit, because the controller blinks it by itself.
- SHIFT + jog runs SEARCH << or >>. It changes direction with the jog and lets go 0.15 s after the jog stops.
- SHIFT + CUE/LOOP CALL 1/2X is CUE/LOOP DELETE. SHIFT + 2X is MEMORY, which stores the current CUE point.
- SMART CFX turns the selected COLOR FX on or off. Its LED follows the firmware's CFX lights.
- SHIFT + SMART CFX selects the next COLOR FX.
- The presenter shows the selected COLOR FX on the "Bars" row of the DECK 1 / DECK 2 boxes, in blue while the
  effect is on.
- SMART FADER is the player's CROSS FADER CURVE switch. The crossfader starts on THRU (off) with the light off, as the
  player does; SMART FADER switches it to curve 2 (`RX3_XFADER_CURVE`) and back. The player shim no longer forces the
  crossfader to A/B at start.
- Unplugging the controller and plugging it back in mid-set keeps what the bridge had chosen: the crossfader curve, each
  deck's pad mode, the COLOR FX and the BEAT FX. The bridge keeps them in the chroot's `/tmp/rx3-bridge-state`,
  which lives as long as the player. Before, the restarted bridge set the crossfader to THRU, the pads to HOT CUE
  and pressed FILTER again, which switched an active effect off. A new player still starts from the defaults.
- The channel level meters read like the library software's. The bridge holds the peak, because the firmware clears its level each
  time its own meter reads it. Each of the controller's 5 LEDs also gets its own dB threshold (-18, -9, 0, +6, +10), set
  from the CC values that light them. Before, a loud track at trim centre lit only 3 LEDs, and all 5 only at full
  trim.
- SHIFT + BEAT > is TAP, and SHIFT + BEAT < is AUTO. The controller's SHIFT reaches the firmware too, so the bridge lets go
  of it while it sends TAP or a CFX key.

## PC emulator (`pc/`, development only)

- `pc/run.sh` runs the player under qemu-user. It also runs this repository's presenter and touch bridge, built
  for x86-64, and a Python viewer window.
- Options: `--size`, `--fit` / `--stretch`, `--filter`, `--usb` and `--touch st|mt|mt-swap`. The `mt` modes fake a
  type-B multitouch USB panel (0..4095).
- `pc/run.sh` rewrites the chroot's `/dev/gpiodrv` (4096 bytes of 0x01) on every run, as `mount-rx3.sh` does on the
  Pi. The firmware writes zeros into it, and a zero left on pin 126 (USB over-current) hangs start-up (found by
  chaparro2001/Rx3-flx4).
- `pc/run.sh` empties the chroot's `/tmp` on every run, like the Pi's fresh tmpfs: the last run's LED table, bridge
  state and the firmware's own FIFOs and locks were read by the next run until replaced. It keeps the previous
  run's logs in `run.prev/` and refuses to start while another emulated player is still running.
- The player log names the LedManager the control shim found and after how many scans.
- Sound on the PC: with a controller plugged into the PC, `pc/pcaudio.c` copies the firmware's master and headphone
  blocks to two FIFOs in the chroot's `/tmp`, and `pc/audio-out.py` plays them on the controller, master on outputs 1/2 and
  headphones on 3/4 as on the Pi. The player is never held up by the PC side (non-blocking writes; with no reader the
  copy is dropped). Delay is about 20 ms of card buffer (`PC_AUDIO_MS`) plus the emulator's own. Only a backlog of
  more than three buffers is dropped (dropping every short burst was heard as clicks), and the headphones are paired
  with the master block for block, as the firmware writes them (timing them separately was heard as an echo and as
  clicks); `run/audio.log` counts drops and gaps. Under qemu it may click and drop out. `--no-sound` turns it off; `run/audio.log` has aplay's
  messages. `run.sh` now rebuilds `pcaudio.so` whenever `pcaudio.c` is newer.
- `pc/run.sh` passes `RX3_FW_IDLE_FPS`, `RX3_QUANTIZE`, `RX3_SEARCH_LATIN` and `RX3_TEMPO_WHOLE_BPM` from the PC's
  environment to the player (they used to be ignored there).
- `pc/Dockerfile` builds the image with the ARM cross compiler and qemu. `pc/build-hostbin.sh` builds the host
  helpers. `pc/test-layout.c` checks the layout and the touch mapping.

## Cleanup before publishing

- All code comments and docs are now in English. This README and the notes have been updated for this fork.
- Removed upstream's `handoff/legacy/` scripts and an old agent prompt. Removed some unused code from the presenter.
- The presenter and the touch bridge share a `struct ui_state` with a magic number, instead of a raw packed
  record. Each program sets the file up when the magic is wrong, so the start-up scripts only create an empty file.
- `vsync_ok` is now cleared when DRM vblank is not available.

## Upstream installer and docs

- Brought in mikayla-fox's root files: `install-rx3.sh` (one-command install or update on a Pi 4 or 5),
  `provision.sh` (optional Pi report and desktop-app cleanup) and `assets/RX3-Plymouth.png` (the boot image).
  `install-rx3.sh` now points at `handoff/` and has `--fit` and `--filter`.
- Brought in and updated her `INSTALL.md`, `KEYMAP.md`, `STATUS.md`, `ROADMAP.md` and `docs/PI4-INSTALL.md`. The
  fork's controls are marked "(fork)" in the key map, and the status separates emulator tests from upstream's
  hardware tests.
- New screenshots from the emulator at 1024x600 (removed later, see "Neutral names").

## Firmware draws at 16 bpp (after salesforcedoc/rbpi4b)

- The player now draws in its own stock format, RGB565, instead of the 32-bit ARGB upstream patched in.
  `RX3_FW_BPP=32` (read when `build-rootfs.sh` builds the chroot) brings the old depth back. `patch-player.py` and
  `/etc/directfbrc` follow the setting, and `fbshim.c` reads the depth back from the player, so they always agree.
- The shim compares rows in 16 bits and widens only the changed ones to ARGB in the snapshot. The presenter, the
  touch bridge and the controller bridge read only the snapshot, so they are unchanged.
- The touch bridge and the controller bridge now read the snapshot instead of the live frame.
- The shim logs its compare-and-copy time, changed rows per frame and frames per 100 s, at 600, 1200, 2400... frames.
- In the emulator: the same picture, and about 6 % less CPU per frame (qemu on a PC hides the memory saving).
  rbpi4b measured 67 % of a core at 32 bpp and 36 % at 16 bpp on a Pi 4. **Still to measure here on a Pi.**
- `pc/fw-depth.sh 16|32` switches an already built PC chroot.
- The shim is built with NEON (`-mfpu=neon -mfloat-abi=softfp`, still call-compatible with the firmware). Its row
  compare and the 565 → ARGB widening, which run on the firmware's own drawing thread every frame, use NEON
  intrinsics; the C versions stay as the fallback (`RX3_NO_NEON`). Checked against them under qemu-arm for all
  65536 colours and a one-bit change at every byte of a row.
- The presenter converts to a 16-bit panel (what the Pi 4's HDMI framebuffer usually is) in a loop the compiler
  vectorises, instead of a per-pixel call: about 18x faster on the PC, the same output. Rotations 90/180/270 are
  unchanged.

## Search without accents (after Tratosca/rx3-toolkit)

- SEARCH ignores accents: typing NINO finds NIÑO, CAFE finds Café, ACAO finds Ação. The firmware compares the
  query and each title through `shape()` (0x1644fc), which only upper-cases a-z. At start-up the control shim
  replaces it with a version that also folds the Latin-1 letters (U+00C0..U+00FF) and Ÿ to plain capitals, one for
  one. The idea and the hook point come from the search-latin module of
  [Tratosca/rx3-toolkit](https://github.com/Tratosca/rx3-toolkit) (MPL-2.0); the code here is our own.
- It is installed only when the function's first two instructions are the v1.19 ones. `RX3_SEARCH_LATIN=0` turns it
  off. Checked under qemu-arm against the original for every UTF-16 unit, and in the emulator with a real library.

## Idle screens at 10 fps

- `RX3_FW_IDLE_FPS` now defaults to 10 (upstream: 20). Once a screen has been static for 10 frames (no frame changing
  24 rows or more), the shim holds each frame to 100 ms; the first busy frame (a playing waveform, a scrolling list)
  returns to the firmware's own rate, so playback is unaffected. A small change on a static screen, such as a
  blinking light, now waits up to 100 ms instead of 50.

## Tempo fader in whole BPM

- The TEMPO fader steps through whole BPM (124.0, 125.0, 126.0...) instead of the firmware's 0.02 % (±6 %) or
  0.05 % (±10/16 %) steps. The centre gives the whole BPM nearest the track's own. In WIDE the firmware's step is
  0.5 %, so the fader lands on the step nearest each whole BPM.
- A runtime hook in `control-shim.c` on `DjEngineIF::setTempoSlider`. It reads the track's BPM and the deck's range
  and moves the fader position to the firmware step nearest the whole BPM. The rounding was checked over every
  14-bit fader position, all four ranges and several BPMs, with an ARM harness under qemu.
- A track without a beat grid keeps the fine steps. A track loaded with the fader off centre keeps the fader's
  percentage until the fader moves. `RX3_TEMPO_WHOLE_BPM=0` turns it off.

## Track-loaded wave on the pads

- When a deck finishes loading a track, the controller plays its own "track loaded" wave along that deck's pad mode
  buttons and pads, as the library software does (note `0x9F`, deck - 1, `0x7F`; message from Mixxx's script for it).
- `control-shim.c` counts finished loads per deck (`DjEngineIF::isLoaded` and `isLoading`) and publishes the counts
  after the level meters in `/tmp/rx3-leds`. The bridge plays the wave when a count changes, so replacing a track
  plays it too.

## Status badge in the side column

- A slot at the foot of the side column shows the worst problem, read every 2 s, and stays empty while all is well:
  AUDIO STOP (the firmware's audio thread stopped writing), LOW POWER (under-voltage), CPU SLOW (throttling), HOT
  (amber from 75 °C, red from 80 °C, where a Pi 4 throttles).
- The presenter reads `/sys/class/thermal/thermal_zone0/temp`, the Pi firmware's `get_throttled` (bits 0 and 2) and
  `<chroot>/tmp/rx3-audio`, which `control-shim.c` now writes when the audio stops and starts again. The column's
  gaps shrink a little to make room (20 px to 13 px at 600 px high).
- `RX3_STATUS_TEST=warm|hot|throttled|power|audio` shows one badge, to check the look.

## Fewer SD card writes

- The rx3 logs go to `/run/rx3` (RAM) by default (`RX3_LOGDIR`). `install.sh` adds a tmpfiles rule that creates
  the folder at boot, keeps the system journal in RAM (32 MB), and warns if swap is a file on the SD card.
- `rx3-controller.log` logs only events. `RX3_BRIDGE_LOG=1` brings back every MIDI message and key, which is tens
  of MB in a busy set.
- `rx3-player.log` stops growing at `RX3_LOG_MAX_MB` (20). Past that the output is read and dropped, so the player
  never blocks.
- The watchdog reads the shim's `/tmp/rx3-audio` instead of looking for a line in the player log, which the cap
  could cut off.
- During a set the SD card is now written only for the player's settings (`root/settings/XdjSettings.dat` in the
  chroot) and the sticks' cue and analysis edits (`RX3_USB`). Both have to survive a reboot. A read-only system
  with a data partition was considered and not done.

## Guide for contributors and agents

- `AGENTS.md` (read by Claude Code through `CLAUDE.md`): the rules (no proprietary material in git, never flash), the
  layout, recovering and unpacking the firmware, how to change the player (static patches and runtime hooks),
  the PC emulator and the checks before a commit.

## Labels in the firmware's style (after wilfredilagan/full-touch-ui-xdj-rx3)

- The presenter's labels (VINYL / SLIP / Q, CFX and its effect, EJECT, POWER OFF, the status badge) use Liberation
  Sans Regular, sized by capital height to match the firmware's own labels as measured on the deck screen (9-10 px
  small labels, 13 px toggle buttons, 16 px values), with half a pixel between letters at the small sizes. The
  firmware's fixed labels are images in a Helvetica-like face; its bitmap font (`NS_FONT_ID_ISO8859_w.bin`) is used
  only for dynamic text such as titles, and matched the labels less well. DejaVu Sans is the fallback, and
  `install.sh deps` now installs `fonts-liberation`. Each label is rendered once and kept, where FreeType used to
  render it on every frame that touched its rows.

## Deck title scrolling: tried and taken out

- Long deck titles scrolled while the deck played (after wilfredilagan/full-touch-ui-xdj-rx3: the shim moved the
  firmware's title text object and called `ui_com_draw_RefreshObject`). That function draws at once in the calling
  thread, and the firmware's own drawing waits for it: in the emulator its frames stalled for 0.3-0.7 s several
  times a minute while a title moved, even at a third of the calls. With the scroll off there were no stalls, so it
  was removed. A version that redraws from the firmware's own drawing thread could come back later.

## Review fixes

- Jog dead zone: once a turn has passed it, the zone stays open until the wheel rests for 0.2 s. Before, the jog's own
  0.08 s idle stop closed it again, so a slow nudge on the side ring went out in jumps of 5 ticks and lost the last
  1-4 ticks of each nudge.
- The bridge saves its state (`/tmp/rx3-bridge-state`) under a lock: the MIDI thread and the light thread both write
  it, and a torn file made a restarted bridge reset the crossfader, pads and effects of a running set. A state file
  of the wrong shape is ignored instead of stopping the bridge.
- Presenter labels longer than the cache key (23 characters) are drawn from their full text instead of matching
  another label that starts the same way.
- Checked and left as is: `put_loads` in `control-shim.c` passes the engine pointer to `DjEngineIF::isLoaded` /
  `isLoading`, but both ignore it and read the PlayEngine at 0x011497d0, which the shim checks first.

## The RMX (after the XDJ-RX3 Toolkit)

- `handoff/rmx/`: a remix effect on the MASTER output, as a library preloaded into the player
  (`librx3_rmx.so`). It is derived from the [XDJ-RX3 Toolkit](https://rx3.marcocinquantasei.com) 1.42 (MPL-2.0): its
  core and its RMX-1000 Roll module. Everything else the Toolkit carries was left out: the module framework and
  loader, the browse service, the OSC, the master roll, the KEY knob mode and the opt-in chain tempo. What remains is one core (hooks, keys
  and pads, the master bus, the screen) and one module.
- The BEAT FX tab reads RMX and shows one row in the BEAT FX / X-PAD strip: KEY | H, the X-PAD, the four sounds,
  BPM | OD | X. KEY is changed by dragging up or down on it (a semitone per 12 px, after 10 px of slop, so a
  finger fits), and a single tap resets it to 0. The X-PAD is 65 px tall; the other controls keep 39 px.
- The row is drawn by the player's own renderer. The tab artwork and the lettering are generated at build time by
  `rmx/make-assets.py`, from the player's `imagedata.dat` and Liberation Sans, so nothing from the firmware is
  stored in the repository. `patch-player.py` raises the image lookup's bound (0x1d192c) so the private images are
  found.
- The second page (BPM): QUANTIZE is one on/off button, + and - of the tempo repeat while held, the tempo buttons
  are wider (the page has its own shares of the row) and `>` takes you back. OVERDUB is labelled OD, with more room
  for the BPM button.
- The tempo hint from the MASTER deck now works: the Toolkit's version never found the deck's BPM; it is read from
  the master deck directly.
- The controller bridge puts the AUX selector on PORTABLE (which arms the RMX) and makes the MIC LEVEL knob the RMX's
  level (`RX3_RMX_LEVEL_CC`, `0x05`).
- `RX3_RMX=0` leaves the player as it was. `build-rootfs.sh` compiles the library, makes the artwork and copies the
  sounds; `rx3-start.sh` and the emulator preload it and pass the `RX3_RMX_*` settings on.

## Jog scaled to the player's jog size

- The controller's jog (111.6 mm, the manufacturer's spec) is smaller than the player's (153 mm, the same as on a larger controller from the same manufacturer). Ticks used to map
  by angle, a turn for a turn, so the same distance under the hand moved the track 1.37x as far as on the player and the
  jog felt too sensitive. `RX3_JOG_SCALE` unset or empty now scales by the diameters (0.73 for `flx4`; `jog_mm` in
  `controllers.py`); `1` gives the old mapping. The default in `rx3-env.sh` was `1` and is now empty.
- A scale below 1 no longer drops slow turns: the fraction of a tick (and of a position pulse) left over is carried
  to the next one. Before, `int(1 * 0.73)` sent nothing.

## Browsing from the controller

- The BROWSE knob push in a list of tracks (a playlist, a folder's tracks) goes back a level, as SHIFT + push does,
  instead of opening the track's menu. A runtime hook in `control-shim.c` on `BrowseEnter` (0x101b84) acts only when
  the knob called it (`UiKey_EncoderPush`), so a touch on a track still opens its menu. `RX3_BROWSE_BACK=0` turns it
  off.
- SHIFT + LOAD on deck 2 (`flx4`: note 0x7A on MIDI channel 7) closes the screen that is up and goes back to the decks:
  the bridge taps BROWSE (with the firmware's SHIFT let go) until the deck screen is back, at most three times.

## Top bar without a side column (1280x800)

- Where the panel has no spare width (1280x800, the firmware's own size, and any stretched panel), the touch buttons
  sit in one top bar, in the same place on every screen (deck, browse, SEARCH, SOURCE, UTILITY, SHORTCUT): x 784..1176,
  y 4..48 in firmware pixels, from just right of the SEARCH screen's search field to just left of INFO. They cover the
  result count, the AND filter and the recording timers. The SEARCH screen's column of buttons under the SEARCH tab is
  gone, and on the deck screen the bar moved right from x 690..965.
- A sixth button, the side column's MENU gear: held, it opens UTILITY (the firmware times the hold); it is lit while
  UTILITY is up. SHORTCUT stays on BROWSE held, now for 0.5 s instead of 2 s, like the
  firmware's own MENU hold (UTILITY appeared 0.46-0.52 s after the touch, measured in the emulator).
- The buttons are 62x44 instead of 52x36. The bar has a backing in the header's own colour, so nothing shows between
  the buttons.
- POWER OFF on the UTILITY screen moved left of the bar (x 546..776).
- The status badge (AUDIO STOP, LOW POWER, CPU SLOW, HOT nn C) is a thin strip over the bottom 12 rows of the picture,
  full width, drawn only while something is wrong.
- With a side column (1024x600 with `RX3_FIT=fit`) nothing changed.

## Watching a headless Pi from the PC

- `pc/pi-view.sh [user@host]` streams the firmware's frame snapshot from a Pi over SSH into `pc/viewer.py`, so a Pi
  with no display can be used from the PC. Clicks in the window go back over SSH to `rx3-touch-bridge --replay` on
  the Pi, rescaled from the viewer's 0..4095 multitouch units to firmware pixels. It shows the firmware's picture
  only: the presenter (and so the touch buttons it draws) does not run without a display, but the touch bridge still
  takes taps on them. Used on the first Pi 4 install to open SOURCE and browse the USB stick.

## No crash dumps from the emulator

- `pc/run.sh` starts its container with core dumps off. Each crash of the emulated player used to leave a file of about
  1 GB (`qemu_*.core`) in `rootfs/root/pdj`.

## SETTINGS: a list on the player's own screen

- Holding MENU for 0.5 s opens a list, on any screen, with settings that so far were only in `rx3.conf`: whole-BPM tempo,
  quantize at start, the RMX, jog sensitivity and dead zone, the crossfader curve and the picture
  filter. The list is in [KEYMAP.md](../KEYMAP.md). The idea of such a screen on the player comes from another project.
- The player reads its settings when it starts, so changes wait for a restart: a bar offers RESTART (held 2 s, since it
  stops the sound) and DISCARD. Nothing is saved before RESTART. The choices go to `handoff/rx3-settings.conf`, read
  after `rx3.conf`. That file is parsed, not run: a damaged line costs that one setting, not the start.
- The player's SHORTCUT and UTILITY screens open from the list (*Shortcut*, *Firmware settings*). Closing the list over
  one of them goes back to the decks. **Changed:** SHORTCUT is no longer in the side column, holding BROWSE no
  longer opens it, and holding MENU opens the list instead of UTILITY.
- On top of the list: the temperature with NORMAL / WARM / HOT (the status badge's limits), CPU and RAM in use. They are
  read only while the list is open. In the PC emulator they are the PC's own.
- *About* in the list opens a window: the logo, the author, the project's address (also as a QR code), the deckberry and
  firmware versions, the controller, the network address and the time since power-on. `pc/make-about-art.py` writes the
  logo and the QR code into `handoff/logo/about-art.h`.
- *Save logs to USB* (`handoff/rx3-save-logs.sh`): the logs, the settings files, the journal since power-on and a summary
  of the system go into a new folder on the stick, which is made writable only for that. Until now nothing here wrote to a
  stick. Each log is cut to its last 5 MB. The files name the tracks played and the Pi's network devices.
- The player's log of the run before is kept as `rx3-player.prev.log`: a crash was wiped by the restart after it.
- Fixed: `RX3_XFADER_CURVE` in `rx3.conf` never reached the controller bridge on the Pi, so SMART FADER always used curve 2.
- Turn off (held 3 s) is in the list; the POWER OFF button on the UTILITY screen is gone.
- Rotation, touch calibration and the display type are left out on purpose: a mistake there could leave no screen to undo it on.
- PC emulator: RESTART works there too, and `run.sh` says so when the PC cannot run ARM programs (`qemu-user-binfmt`).
  However `run.sh` ends (terminal closed, killed, edited while it runs), the player now stops with it, and a second one no
  longer starts next to the first.

## The player's log is written at once

- `rx3-start.sh` sent the player's output through `head -c`, which writes to a file only in blocks of 4 KB. The start-up
  waits for the line "control adapter ready" before it attaches a stick that is already plugged in, so that could take up
  to 30 s, and the last lines before a crash could be lost. `head` now runs unbuffered (`stdbuf -o0`). Checked on a Pi 4
  with the same pipeline outside the player: the line shows up at once, and the size limit still works.

## The project's logo on the empty deck screen

- While no track is loaded, the deck screen shows the deckberry logo instead of the original one.
  `handoff/replace-logo.py` writes it over the two original images (492x70 and 560x92, RGB565) in the chroot's copy of
  `imagedata.dat`; `build-rootfs.sh` runs it. It checks the original pixels first and writes nothing if they are not
  firmware 1.19's. `--original` puts the player's own artwork back.
- The source is `assets/logo.svg`. After changing it, `python3 pc/render-logo.py` redraws the two PNGs in
  `handoff/logo/` and the README's `assets/logo-banner.svg`.
- An installed Pi needs `replace-logo.py` run once by hand: `install-rx3.sh --update` keeps the existing runtime.

## Neutral names

- The project is now called **deckberry** and has its own repository, with a history that starts here. The README opens with a statement that it is not affiliated with the
  manufacturer of the firmware, the controllers or the library software.
- The docs and code comments say "the player", "the controller", "the manufacturer" and "the library software" instead
  of product and company names. Controllers go by their profile ids (`flx4`, `ddj400`, `grv6`, `flx6`).
- Names stay where something depends on them (download URLs, USB and ALSA ids, paths on the stick, `RX3_*` settings, the
  `rx3` service and file names) and in credits and licence notices. Nothing changes for an installed Pi.
- The screenshots and the scaling-filter comparison image, which showed the original interface, are gone.
- Apart from comments, only the description of the `rx3` service and three messages of the PC tools changed.

## Settings reaching the controller bridge

- Fixed: on the Pi, `bridge-start.sh` passed only some settings to the controller bridge, so it never saw `RX3_RMX`
  (the SETTINGS item: MIC LEVEL stayed the RMX level with the RMX off), `RX3_RMX_LEVEL_CC`, `RX3_CONTROLLER`, the
  blink periods or the meter fall. It now passes every `RX3_*`. Checked on the PC with a fake `systemd-run`; not on a Pi.
- The README's update steps now copy `rx3-settings.conf` too.

## Updates and crashes

- Fixed: `install.sh` (so also `install-rx3.sh --update`) rebuilt only the player shim: changes to the RMX or to
  `patch-player.py` reached only a new installation. The new `build-player.sh` builds the patched player, the shim, the
  RMX and `directfbrc` from the chroot's own copy of the firmware; `build-rootfs.sh` and `install.sh` both call it, and
  the update backup now keeps those files too.
- The controller bridge, the presenter and the touch bridge are started again if they crash (systemd
  `Restart=on-failure`); the presenter now runs as its own unit, `rx3-present`. A program that keeps failing is given up
  on after five tries.
- Fixed: a race between the bridge's two threads when the pad mode changed could stop the controller or its lights.
- Checked on the PC: `build-player.sh` on a temporary chroot gives the same player and RMX artwork as `build-rootfs.sh`
  did; the restart settings with throwaway user units; the bridge with fed-in pad messages. Not on a Pi.

## USB sticks, lighter work and tests

- USB overlays: only the current and the previous `cow-*` folder of a stick are kept (each new export made another).
- At start-up every partition of a stick is offered, as on hot-plug (only the first was). Both skip an EFI partition and
  the disk the Pi itself runs from.
- Sticks are mounted `nosuid,nodev`, and "Save logs to USB" refuses a `deckberry-logs` that is a link.
- The player shim looks up the real `write()` once, and no longer measures audio peaks on the audio thread or writes the
  list of key names at every start (nothing read either).
- The touch bridge sleeps until there is input, unless a finger is down or it is waiting for something.
- Removed: the fallbacks for a shim without frame snapshots, an unreachable RELOOP path in the controller bridge, and
  the unused `fbdump.py`, `fft-check.py`, `wavstats.py` and `rx3-probe.sh`.
- New tests: `pc/test-bridge.py` (MIDI in, player keys out) and `pc/test-shim.c` (search without accents, whole BPM),
  whose calculations moved to `handoff/shim-logic.h`.
- Checked on the PC: all tests, the ARM shim and host programs compile, one frame drawn by the new presenter, the stick
  changes with stand-in folders and commands. Not in the emulator with the player, not on a Pi.

## New look for the RMX and the buttons in the picture

- RMX row: the key, OVERDUB over HOLD, KICK SNARE over CLAP HI HAT, the tempo, and an X-PAD of five cells (1/8 to 2/1
  beat, the other way round from before) in place of the LED dots. Grey lines, and the player's orange for what is on.
- Turning OVERDUB off now clears the loop. The X (clear) button is gone, and with it the X-PAD changing the speed of a
  recorded loop.
- The second page: AUTO | TAP, QUANTIZE, back, and `/2 - tempo + x2`.
- The deck screen's effects panel is redrawn (design by the maintainer): effect name (blue while BEAT FX is on), beat or
  %, BPM, QUANTIZE, the channel, then COLOR FX. The msec line is gone, and COLOR FX left the "Bars" row of the deck
  boxes. A tap on a control goes to where the player draws it. The maintainer saw it working in the emulator.
- The log says when the LED table is still missing after 10 s (one PC run never found it: no lights, cause unknown), and
  the COLOR FX name no longer waits for that table.
- VINYL, SLIP and Q have one width; EJECT says `HOLD 2 s`, lettered like the player's button above it.
- New test `pc/test-rmx.c`: what each cell of the row draws and what a touch does.
- Checked on the PC: that test under qemu; the maintainer saw the new row working in the emulator (before the X-PAD
  lengths changed to 1/8 - 2/1). Taps on the effects panel and every BEAT FX one by one: not checked. Not on a Pi.

## Cues saved to the stick

- New setting *Save cues to USB* (`RX3_USB_WRITE`, off by default): the stick is mounted writable instead of behind the
  copy-on-write overlay, so cues and analysis go to it, as on a real player. EJECT flushes it and makes it read-only.
- Checked on the PC: `pc/test-usb-attach.sh` (stand-in mount commands) and the SETTINGS tests. Not with a real stick,
  and not yet whether the library software reads what the player wrote. The PC emulator still works on its own copy.

## Bluetooth speaker

- SETTINGS, *Bluetooth speaker* (with CONNECTED, DISCONNECTED or OFF on its row): opening it turns Bluetooth on and
  searches; REFRESH; *My devices* (a tap connects or disconnects, a bin forgets) and *Other devices*; closing it with nothing connected turns
  Bluetooth off. A connected speaker gets a copy of
  the master; the controller's outputs 1/2 (master) and 3/4 (headphones) go on as before. It applies at once, without a
  restart. The speaker is remembered and connected again at the next start. It never searches or reconnects by itself while
  music plays.
- The player shim copies the master into a FIFO (`bt-tee.h`), never waiting on it; `rx3-bt.py` (unit `rx3-bt`) pairs
  with `bluetoothctl` and plays through BlueALSA. New packages: `bluez`, `bluez-alsa-utils` (`./install.sh deps`).
- The speaker is late (Bluetooth), so it is for listening, not for mixing by. Its volume is its own: the controller's
  MASTER knob is not expected to change it.
- Checked on the PC: `pc/test-bt.py` (stand-in `bluetoothctl`), the tee in `pc/test-shim.c`, the window in the SETTINGS
  tests and drawn at 1024x600; the shim and PC programs build. Earbuds paired and connected on the PC. **Not tried: a real speaker**, the copy from the running
  player, BlueALSA, the delay, dropouts, Wi-Fi next to Bluetooth, and anything on a Pi.

## Still to check on a Pi

- The 1024x600 HDMI panel: EDID, `RX3_DISPLAY=hdmi` and the USB touch axes.
- The presenter's CPU at 60 fps with the default bilinear filter.
- SETTINGS (restart, turn off), and EJECT with a real stick (holding it, then removing it).
- The new controller combos and the VINYL / SLIP / Q buttons with the real firmware timing.
- `install-rx3.sh` with `--fit fit`.
- The CPU saving of the 16 bpp firmware depth.
- The RMX: its CPU on the audio thread, and the sound on the controller.
