# Key map — controller (`flx4` and `ddj400` profiles) → player firmware

"Player" below means the function in the player firmware. Rows marked **(fork)** are new or changed in this fork. They have
been tested in the PC emulator with a real `flx4` controller, but not yet on a Pi. The `ddj400` shares most of the layout;
the fork's additions were only tried on `flx4`.

## Decks (each side)

| Control | Alone | With SHIFT |
|---|---|---|
| PLAY/PAUSE | Play / pause | SLIP |
| CUE | Cue (the player's own cue behaviour: set, preview, return) | — *(not mapped: jump to start)* |
| Jog wheel | Top: touch-sensitive, scratches/holds like the player's jog in VINYL mode; side: pitch bend. An untouched wheel has a small dead zone (5 ticks, `RX3_JOG_DEADZONE`), so lifting or shaking the controller does not nudge the decks **(fork)** | **SEARCH ◀◀ / ▶▶**, held while the wheel turns **(fork)** |
| TEMPO slider | Tempo, in whole BPM: 124.0, 125.0, 126.0... (centre: the whole BPM nearest the track's own) **(fork)** | — |
| BEAT SYNC | Sync on/off | Cycle this deck's tempo range (±6% → ±10% → ±16% → WIDE) |
| BEAT SYNC, long press | Make this deck the tempo MASTER | — |
| LOOP IN (`flx4`) / IN/4BEAT (`ddj400`) | Tap to set the loop-in point or hold during playback to create a four-beat loop. During a loop: loop-in adjust (turn the jog, press again to finish) | Same |
| LOOP OUT | Loop out. During a loop: loop-out adjust — turn the jog to move the loop end (one rotation = 1.8 s; anticlockwise shortens, down to ~7 ms for the stutter/roll effect), press again to finish | Same |
| 4 BEAT/EXIT (`flx4`) / RELOOP/EXIT (`ddj400`) | Tap to exit an active loop or resume the previous loop at its loop-in point | Existing shifted mapping |
| CUE/LOOP CALL ◀ (1/2X) | Call the previous memory cue or loop | **CUE/LOOP DELETE** (the memory point the paused deck is on) **(fork)** |
| CUE/LOOP CALL ▶ (2X) | Call the next memory cue or loop | **CUE/LOOP MEMORY**: stores the current CUE point, so set a CUE first **(fork)** |
| Headphone CUE | Headphone cue on/off for the channel | QUANTIZE on/off for that deck (both decks start **on**, `RX3_QUANTIZE`) |

## Pads

Press a mode button again without SHIFT to switch to its alternate bank. The pad lights follow the firmware on each
deck.

| `flx4` button | `ddj400` button | Player modes |
|---|---|---|
| HOT CUE | HOT CUE | Hot Cue ↔ Gate Cue |
| PAD FX 1 | BEAT LOOP | Slip Loop ↔ Release FX |
| BEAT JUMP | BEAT JUMP | Beat Jump ↔ Beat Jump 2 |
| SAMPLER | SAMPLER | Beat Loop ↔ Beat Loop 2 |

In Hot Cue, pads 1–8 set or jump to cues A–H. SHIFT + a populated cue pad deletes it. In Gate Cue, a tap jumps and
stops, and holding a pad plays until release before returning to the cue and stopping.

The pad lights show the firmware's state: set hot cues lit, empty ones dark; the active loop/jump pad in the other
modes. With QUANTIZE on, a hot cue pressed while playing jumps on the next beat (up to half a second at 124 BPM).
That is the player's own behaviour, not lag.

## Lights

The controller's lights follow the firmware's own LEDs, with the timing the library software uses **(fork)**:

- PLAY, CUE, BEAT SYNC, headphone CUE, MASTER CUE, the pad mode buttons and the pads light as the player lights them.
- In a playing loop, LOOP IN and LOOP OUT blink together every 1 s, in step on both decks and with PLAY, SYNC and
  RELOOP. While one end of a loop is being adjusted, only that end blinks, every 500 ms.
- A paused CUE blinks every 500 ms.
- BEAT FX ON/OFF stays lit while an effect is on (the controller blinks it by itself).
- SMART CFX is lit while a COLOR FX is on, and SMART FADER while the crossfader is on a curve.
- Loading a track plays the controller's own "track loaded" wave along that deck's pad mode buttons and pads, as in
  the library software **(fork)**.
- The level meters hold the peak and light like the library software does: about 4 of 5 LEDs on a loud track at trim centre,
  with the top LED on peaks.

## Mixer

| Control | Player |
|---|---|
| TRIM, EQ HI/MID/LOW, channel fader (×2) | Same on the player's CH1/CH2 |
| CFX knob (×2) | COLOR knob for that channel |
| SMART CFX | Turns the selected COLOR FX on or off **(fork)** |
| SHIFT + SMART CFX | Selects the next COLOR FX: FILTER → SPACE → DUB ECHO → SWEEP → NOISE → CRUSH (starts on FILTER) **(fork)** |
| SMART FADER | The player's CROSS FADER CURVE switch: THRU (the default, crossfader off, light off) ↔ curve 2 (`RX3_XFADER_CURVE`, light on) **(fork)** |
| Crossfader | Crossfader (CH1 = A, CH2 = B), once SMART FADER has switched it on **(fork)** |
| MASTER LEVEL | Master level |
| MASTER CUE | Master to headphones on/off |
| HEADPHONES LEVEL / MIX | Headphone level / cue–master mix |
| MIC LEVEL | The RMX's level (`RX3_RMX_LEVEL_CC`); the bridge puts the AUX selector on PORTABLE, which arms the RMX **(fork)** |

## Browse and load

| Control | Player |
|---|---|
| BROWSE turn | Rotary selector (scroll lists) |
| BROWSE push | Deck screen: open the library where you left it. Any other screen: select / open the focused item (e.g. the highlighted USB on the SOURCE screen). In a list of tracks (a playlist, a folder's tracks): BACK a level, instead of the track's menu **(fork, `RX3_BROWSE_BACK`)** |
| SHIFT + BROWSE push | BACK |
| LOAD (deck 1 / deck 2) | Load the highlighted track |
| SHIFT + LOAD (deck 2) | Close the screen that is up and go back to the decks **(fork)** |

## Beat FX

| Control | Player |
|---|---|
| BEAT FX SELECT | Next effect (DELAY, ECHO, PING PONG, SPIRAL, HELIX, REVERB, FLANGER, PHASER, FILTER, TRANS, ROLL, SLIP ROLL, PITCH, VINYL BRAKE) |
| SHIFT + BEAT FX SELECT | Previous effect |
| BEAT ◀ / ▶ | Beat length shorter / longer |
| SHIFT + BEAT ▶ | **TAP** (beat FX tempo) **(fork)** |
| SHIFT + BEAT ◀ | **AUTO** (back to the track's BPM) **(fork)** |
| CH SELECT slide | CH1 / CH2 / MASTER |
| LEVEL/DEPTH | Effect level/depth |
| ON/OFF | Effect on/off |

## On the screen

- **Firmware touch UI**: every on-screen control of the player itself: source, library, tabs, INFO, SHORTCUT,
  MY SETTINGS, waveform zoom, deck panels.
- **Side column** **(fork)**, when `RX3_FIT=fit` leaves spare width (1024x600: 64 px): SOURCE, BROWSE, TAG LIST,
  PLAYLIST, SEARCH and MENU (hold: the SETTINGS list). The button for the current screen is lit in the player's
  selection blue.
- **Top bar** **(fork)**, without spare width (1280x800, or a stretched picture): SOURCE, BROWSE, TAG LIST, PLAYLIST,
  SEARCH and the MENU gear (hold: the SETTINGS list), at the right of the header between the search field and INFO, in the same place on
  every screen. The recording counter, which used to be there, is moved to just after the
  REMAIN bar (both panel sizes); the SEARCH screen keeps the player's own place for it.
- **SETTINGS** **(fork)**: MENU held for 0.5 s opens this list on any screen, and a tap on MENU or the X closes
  it; a finger scrolls it. (With the list closed, a tap is the player's own MENU, such as the track filter on the browse
  screens.) On top it shows the temperature (NORMAL, WARM from 75 °C, HOT from 80 °C, where a Pi 4 slows itself
  down), and the CPU (all cores together) and memory in use, read once a second. Below are *Shortcut* and *Firmware settings* (the player's own SHORTCUT and UTILITY screens), the settings below, *Restart player* (hold 2 s) and *Turn off* (hold
  3 s). The music goes on while it is open. A change is marked in blue and waits for a restart: **RESTART** (hold 2 s)
  saves the changes and restarts the player, which stops the sound for a while; **DISCARD** drops them. Closing the
  list keeps them waiting; turning off loses them. Under *Recording*, *Recording device* picks the stick (USB1 or USB2)
  and *Master record* starts and stops the player's own recorder, which writes the master to that stick as
  `PIONEER REC/REC001.WAV`, `REC002.WAV`...; a red dot blinks beside STOP. It needs *Save cues to USB* on and a
  stick the player can write. RESTART, *Turn off* and EJECT close the file first. After a power cut or a crash, what was
  saved is kept as `UNFINISHED01.WAV` at the next START; pulling the stick out while recording can damage it. *Save logs to USB* copies the
  logs to the stick, into a new folder `deckberry-logs/<date>/`; its button then says SAVED USB1 (or USB2), NO STICK or
  FAILED. It writes while the player reads, so press it between tracks rather than while one is loading. *About* opens a window with the logo, the
  project's address (also as a QR code), the deckberry version (date and commit), the firmware version, the controller, the
  network address and the time since power-on; its X, or a tap beside it, goes back to the list.

  | Setting | Choices | In `rx3.conf` |
  |---|---|---|
  | Tempo in whole BPM | OFF, ON | `RX3_TEMPO_WHOLE_BPM` |
  | Quantize at start | OFF, ON, PLAYER (as the player or the stick has it) | `RX3_QUANTIZE` |
  | RMX | OFF, ON | `RX3_RMX` |
  | Save cues to USB | OFF, ON: see README, `RX3_USB_WRITE` | `RX3_USB_WRITE` |
  | Jog sensitivity | AUTO, 0.50 to 1.50 | `RX3_JOG_SCALE` |
  | Jog dead zone | OFF, 3, 5, 8, 12 | `RX3_JOG_DEADZONE` |
  | Crossfader curve | 1, 2, 3: the one SMART FADER switches on | `RX3_XFADER_CURVE` |
  | Picture filter | SMOOTH, SHARP, AREA, FAST | `RX3_FILTER` (empty, `area-sharp`, `area`, `nearest`) |

  *Bluetooth speaker*, under *Firmware settings*, shows CONNECTED, DISCONNECTED or OFF and opens a window that applies
  at once, without a restart. Opening it turns the Pi's Bluetooth on and searches (not while music plays); **REFRESH**
  searches again. *My devices* are the speakers paired before, *Other devices* what the search found. Put a new speaker
  in pairing mode and tap it: the master plays on it as well as on the controller, and the headphones stay on the
  controller. A tap on the connected one, which shows **DISCONNECT**, disconnects it, a disconnected one of yours has a bin to forget it. Three moving dots by
  *Other devices* mean it is turning on or searching, and in place of CONNECT, that it is connecting; words appear only when something fails. Closing the window
  with no speaker connected turns Bluetooth off; a connected speaker is connected again at the next start. Bluetooth
  sound arrives late: listen on it, mix on the headphones. Use the speaker's own volume; the controller's MASTER knob
  is not expected to change it.
- **Status badge** **(fork)** at the foot of the side column (without one: a thin strip along the bottom edge), empty
  while all is well: **AUDIO STOP** (the firmware's
  audio stopped), **LOW POWER** (under-voltage), **CPU SLOW** (throttling), **HOT nn C** (amber from 75 °C, red from
  80 °C).
- **VINYL / SLIP / Q** **(fork)** at the right end of each deck's title bar: the jog mode, SLIP and QUANTIZE for that
  deck, lit from the firmware's own LEDs.
- **COLOR FX** **(fork)** on the "Bars" row of the DECK 1 / DECK 2 boxes: the selected effect, blue while it is on.
- **EJECT USBn** **(fork)** on the SOURCE screen (hold 2 s).
- **SEARCH without accents** **(fork)**: the firmware's keyboard has no accented letters, so the search ignores
  them: NINO finds NIÑO (`RX3_SEARCH_LATIN=0` turns this off).
- **Tempo in whole BPM** **(fork)**: the TEMPO fader steps 124.0, 125.0, 126.0... within the deck's range, instead of
  the firmware's 0.02–0.05 % steps. In WIDE (0.5 % steps) it lands on the nearest step, so 125.3 can show. A track
  without a beat grid keeps the fine steps, and a track loaded with the fader off centre keeps the fader's
  percentage until the fader moves. `RX3_TEMPO_WHOLE_BPM=0` turns this off.
- **RMX** **(fork)**: the BEAT FX tab reads RMX; a tap turns the BEAT FX / X-PAD strip into the RMX row: the key,
  OVERDUB over HOLD, KICK SNARE over CLAP HI HAT, the tempo (opens the BPM / QUANTIZE page), and the X-PAD (1/8 to 2/1
  beat). Drag up or down on the key for the pitch (a semitone per 12 px). Turning OVERDUB off clears the loop. More in
  [handoff/rmx/README.md](handoff/rmx/README.md).
- **USB mouse** (when no touch panel): left = touch, wheel = browse, right = BACK, middle = ENTER.

## USB keyboard

| Key | Action |
|---|---|
| ESC (hold 1 s) or Ctrl+C | Stop the player, back to the console |
| F5 | Restart the player |
| F12 | Diagnostic snapshot to `~/rx3-diag-<time>.txt` |

## Not mapped yet

Controls that send MIDI the bridge ignores (see [`ROADMAP.md`](ROADMAP.md), phase 2):

- SHIFT + CUE (jump to track start), SHIFT + jog touch, SHIFT + BEAT FX ON/OFF, SHIFT + BROWSE turn.
- SHIFT + pads in BEAT LOOP / BEAT JUMP mode (e.g. beat jump size).
- Standalone Keyboard, Key Shift and Sampler functions. Their controller layers are used for the player's pad modes.
- SHIFT + LOAD on deck 1.

Player functions with no control on `flx4`: MASTER TEMPO (key lock), REVERSE, beat FX on the MIC channel, MIC/AUX inputs,
recording. VINYL, SLIP and QUANTIZE have touch buttons; most of the rest is reachable in the firmware's own touch UI.
