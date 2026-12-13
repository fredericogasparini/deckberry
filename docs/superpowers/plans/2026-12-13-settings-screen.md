# Settings Screen Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A list of settings on the player's touch screen, opened with MENU, saved on the Pi and applied by a restart.

**Architecture:** A new header, `settings-ui.h`, holds the item table, the geometry and the file format, shared by the
two existing programs. `touch-bridge.c` owns the state and the actions; `fb-present.c` only draws what the shared
`ui_state` says. The root helper `rx3-priv.sh` performs the restart.

**Tech Stack:** C (no new libraries), shell, the PC emulator.

**Spec:** [2026-12-13-settings-screen-design.md](../specs/2026-12-13-settings-screen-design.md)

## Global Constraints

- Docs, comments and on-screen text in English; no product or company names in prose.
- Geometry in firmware pixels (1280x800); rows at least 64 px high (48 px on the 1024x600 panel).
- Nothing in `handoff/` depends on `pc/`. No firmware address changes.
- Commit only when the user says so; `rx3-settings.conf` goes in `.gitignore`.

## Review Focus

1. A stray tap on RESTART during a set: nothing happens before 2 s (Task 2).
2. A hand-written value outside the table (`RX3_JOG_SCALE=0.85`): shown, and not overwritten by another change (Task 1).
3. The settings file cut short or damaged: the player still starts, with the other settings (Task 3).
4. A drag that starts on an item: scrolls, and does not change that item (Task 2).
5. MENU tapped while another finger is on the player's picture: that touch is released, not stuck (Task 2).

### Task 1: The settings model

**Files:** Create `handoff/settings-ui.h`, `pc/test-settings.c`; modify `handoff/pi-controls.h`.

**Produces:**
- `struct set_item {const char *label,*env;int kind;const char *const *names,*const *values;int n;}`, kinds
  `SET_SECTION, SET_CHOICE, SET_LINK, SET_HOLD`, and the table `set_items[]` with `SET_N`.
- `int set_index(int item,const char *value)` (-1: not in the table); `int set_next(int item,int index,int dir)`.
- `int set_save(const char *path,const int *changed,const int *index)`: merges into the file, writes `.new`, renames.
- `int set_hit(int scroll,int pending,int x,int y,int *item,int *dir)` and `int set_scroll_max(int pending)`.
- `ui_state` gains `set_open, set_scroll, set_pending, set_held` and `set_value[]`; new `UI_STATE_MAGIC`.

- [ ] Write `pc/test-settings.c`: every table value round-trips; `0.85` gives -1; saving one item leaves the others in
  the file as they were; each visible row is hit at its centre; scroll stays between 0 and the maximum.
- [ ] Run it: it must fail to compile. Implement the header. Run it: `test-settings: ok`.

### Task 2: Opening, editing, pending bar (`touch-bridge.c`)

**Consumes:** Task 1. **Produces:** the `ui_state` fields, and `restart` on the `rx3-priv` FIFO.

- [ ] MENU toggles `set_open` on release and sends no key. While open, no touch reaches the player; a finger already
  on the picture is released. A side-column screen button closes SETTINGS and works as usual.
- [ ] A tap changes a choice (left half of the value: previous; right half: next). Movement over 12 px scrolls instead.
- [ ] Utility: close, then hold `K_MENU` for 2.5 s from the main loop. Shortcut: close, then `shortcut_open()`.
- [ ] RESTART (2 s): `set_save`, then `restart`. If saving fails, log it, keep the changes pending, do not restart.
  DISCARD: back to the start values. Turn off (3 s): as POWER OFF today.
- [ ] Remove BROWSE hold, UI_SHORTCUT from the column and UI_POWER from UTILITY; update `pc/test-layout.c` to six buttons.

### Task 3: Saving and restarting (shell)

**Files:** `rx3-env.sh`, `rx3-priv.sh`, `input-hotplug.sh`, `.gitignore`, `pc/run.sh`.

- [ ] `rx3-env.sh` reads `rx3-settings.conf` after the other two, taking only lines that match the eight known names and
  `[A-Za-z0-9.-]*`; it does not run the file. Check with a damaged file: the good lines apply, the rest is ignored.
- [ ] `rx3-priv.sh`: `restart` runs `systemctl restart rx3 --no-block`.
- [ ] `input-hotplug.sh` passes the eight settings and the file's path to the touch bridge.
- [ ] `pc/run.sh` reads the same file and starts again on `restart`, so the whole path can be tried on the PC.

### Task 4: Drawing (`fb-present.c`)

- [ ] `settings_draw()` paints the list over the firmware picture in `comp`: title, sections, values, links, hold
  progress, scroll bar and the pending bar. The MENU button is lit while open. No drawing when nothing changed.
- [ ] Render it at 1024x600 and 800x480 and look at both pictures: no cut or overlapping text.

### Task 5: Try it and document it

- [ ] `test-layout`, `test-settings`, `bash -n`, builds without new warnings; the player starts in the emulator.
- [ ] The user tries it in the emulator: open, change, discard, restart, Utility, Shortcut, music still playing.
- [ ] Update KEYMAP, README, STATUS, ROADMAP and `docs/CHANGES.md`. Then on the Pi, with the user's go-ahead.
