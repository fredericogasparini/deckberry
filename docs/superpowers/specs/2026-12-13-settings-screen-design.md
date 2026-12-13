# Settings screen: design

**Why.** Today several options are changed only by editing `handoff/rx3.conf` from a PC. After installing, the person
playing should not need a PC. The screen is also the home for later items (a Bluetooth speaker, for example).

**What was agreed (2026-12-13)**

- A tap on MENU (side column, or the gear in the top bar) opens and closes SETTINGS on any screen. It replaces
  "hold MENU for UTILITY".
- It is a list with sections, not tiles. English labels, the player's own colours, scrolled with a finger.
- Changes apply when the player restarts. While there are changes, a bar says "Restart the player to apply the
  changes" with two buttons: RESTART and DISCARD.
- SHORTCUT leaves the side column, and holding BROWSE no longer opens it. It opens only from the list.

**Changed after trying it (2026-12-13)**

- MENU has to be held: a tap is the player's own MENU (the track filter on the browse screens).
- Choosing Shortcut while it is up stays there; closing the list over it goes to the decks. The same for Utility.
- Utility is called "Firmware settings".
- Browse push goes back and Search ignores accents are not in the list: they are improvements, always on.
- Crossfader curve (1, 2, 3) under CONTROLLER, and an About window (logo, author, address with a QR code, versions) opened from SYSTEM.
- Save logs to USB, under SYSTEM.
- Three blocks on top of the list: temperature (with NORMAL / WARM / HOT), CPU % and RAM %.

**The list**

| Section | Item | Values | Setting |
|---|---|---|---|
| (top) | Temperature, CPU, RAM | to look at only | |
| | Shortcut, Firmware settings | open the player's own screen | |
| PLAYER | Tempo in whole BPM | OFF, ON | `RX3_TEMPO_WHOLE_BPM` 0, 1 |
| | Quantize at start | OFF, ON, PLAYER | `RX3_QUANTIZE` off, on, firmware |
| | RMX | OFF, ON | `RX3_RMX` 0, 1 |
| CONTROLLER | Jog sensitivity | AUTO, 0.50 to 1.50 in steps of 0.10 | `RX3_JOG_SCALE` empty or the number |
| | Jog dead zone | OFF, 3, 5, 8, 12 | `RX3_JOG_DEADZONE` 0, 3, 5, 8, 12 |
| | Crossfader curve | 1, 2, 3 | `RX3_XFADER_CURVE` 1, 2, 3 |
| DISPLAY | Picture filter | SMOOTH, SHARP, AREA, FAST | `RX3_FILTER` empty, area-sharp, area, nearest |
| SYSTEM | Save logs to USB | a button that shows the result | |
| | Restart player | hold 2 s | |
| | Turn off | hold 3 s | |
| | About | opens its window | |

**My calls**

- RESTART in the bar is a 2 s hold too: it cuts the sound, and a stray tap during a set must not.
- Nothing is written until RESTART. Closing the screen keeps the changes pending; turning off drops them.
- Values are saved in `handoff/rx3-settings.conf` (not in git), read after `rx3.conf`, so the screen wins. Only items
  that were changed on the screen are written. A value set by hand that is not in the table is shown as it is and
  kept until the item is changed.
- POWER OFF moves from the UTILITY screen to the list, so there is one place for it.
- The music keeps playing while the screen is open; its touches do not reach the player underneath.

**Not included:** rotation, touch calibration and display type (a mistake could leave no usable screen), Bluetooth,
driving the list with the BROWSE knob.

**Approaches**

1. *Draw it in the presenter, as the buttons already are (chosen):* no new process, same look, works at every size.
2. *A separate program over the player:* two programs would compete for the framebuffer and the touch panel.
3. *A page opened from a phone:* needs a network, and it would not be on the player's screen.
