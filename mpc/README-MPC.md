# MilkyTracker on the MPC Live III

MilkyTracker (FastTracker II style tracker) running full screen on the Akai MPC Live III through the
MPC 3.11 Launchers enhancement. Built from https://github.com/djenzyme/MilkyTrackerMPC (GPLv3).

## Install

1. Copy `Launchers/MilkyTracker/` from the release zip to the SD card (exFAT), merging with an
   existing `Launchers` folder. Use the SD card, not a USB stick (USB sticks stall on every save).
2. MPC: Preferences > Enhancements > Enable Enhancements.
3. **Save your MPC project first**: the launcher stops the MPC software and restarts it afterwards.

## Folders

- `MilkyTracker/` at the top of the card: `Songs`, `Samples`, `Instruments`, `Exports`. File dialogs
  start here; you can browse the whole card from them (MPC samples included: WAV, AIFF and more).
- `Launchers/MilkyTracker/home/`: settings. Delete `home/` to reset everything.
- `Launchers/MilkyTracker/launch-log.txt` and `milkytracker-log.txt`: logs for troubleshooting, only
  written with `LOGS=1` in `run.sh` (off by default to spare the SD card).

## Touch screen

| Gesture | Does |
| --- | --- |
| Tap / drag | Left mouse button (buttons, sliders, pattern cursor, sample selection) |
| Hold **SHIFT** + tap | Right mouse button (context menus, right-click functions) |
| Two-finger drag up/down | Scroll wheel (pattern, lists, file browser) |
| Two-finger tap | Show / hide the on-screen keyboard |

The picture is scaled up evenly, never stretched. The default resolution, **640x400**, is the
largest the layout allows: exactly 2x, crisp, filling the screen. Higher resolutions in Config >
Layout show more pattern rows but smaller text (800x500 = 1.6x and also fills the screen; 1280x800
is pixel-for-pixel); shapes other than the screen's get black borders. Odd sizes are scaled with
"sharp bilinear" so small text stays crisp. A resolution change takes effect after a restart.

## On-screen keyboard

Show it with a two-finger tap or the **NOTES** button; hide it with **Hide** or the same again. The
tracker shrinks evenly into the space above it, so nothing is covered.

- **Shift**, **Ctrl**, **Alt** apply to the next key (or the next tap on the tracker), then release.
  **Caps** stays on.
- **Fn** switches the number row to **F1-F12** (F1-F8 select the octave) and q-t to Home, End, PgUp,
  PgDn, Ins.
- Keys behave like a real keyboard: in the pattern editor the letter rows play/enter notes, held while
  your finger is down. Arrows, Bksp and Del repeat when held.

A USB computer keyboard and mouse plugged into the MPC also work (the mouse gets its own pointer).

## MPC controls

| Control | Does |
| --- | --- |
| Pads | Play / enter notes: 16 notes chromatically, pad 1 = MIDI note 60 (middle C) |
| **-** / **+** | Pads down / up an octave |
| **PLAY** | Play song (Enter) |
| **PLAY START** | Play pattern from the start (Ctrl+Enter) |
| **STOP** | Stop (Esc). **Hold 1 s: quit to the MPC** |
| **REC** | Edit (record) mode on/off (Space) |
| Data wheel | Cursor up/down a row (with SHIFT: page up/down) |
| **<** / **>** | Cursor left/right |
| **<<** / **>>** | Previous/next channel |
| **UNDO** | Undo (with SHIFT: redo) |
| **LOAD** (BROWSE) | Load song (Ctrl+O) |
| **SAVE** | Save song (Ctrl+S); with SHIFT: Save As |
| **NOTES** | On-screen keyboard |
| **SHIFT** | Held: taps become right clicks; changes wheel/UNDO/SAVE as above |

With `LOGS=1`, other buttons are listed in `launch-log.txt`/`milkytracker-log.txt` when pressed, if
you want more mapped. A MIDI keyboard on the MPC's USB or MIDI ports also plays notes (all channels).

These assume MilkyTracker's default **MilkyTracker** edit mode. In **FastTracker II** edit mode
(Config > Misc.) Esc quits the program, so STOP would quit too.

## Loading samples

- Sample editor (**sample** button, or the instrument list) > **Load**, or the **file** (Disk Op)
  screen: tap a file to select it, then the dialog's Load/OK button (a quick double-tap also works).
  Two-finger drag scrolls the list.
- Folders: tap a folder to open it, `..` to go up. The MPC's own samples are on the same card.
- Formats: WAV, AIFF, IFF/8SVX, raw; instruments XI, PAT; modules XM, MOD, IT, S3M and many more.

## Saving and exporting

- **SAVE** button or Ctrl+S saves the song; the first save asks for a name (type it with the on-screen
  keyboard). Save to `MilkyTracker/Songs`.
- To use a song on the MPC: Disk Op (**file**) > WAV export, into `MilkyTracker/Exports`. Load the WAV
  in the MPC browser afterwards.

## Quitting

**Hold STOP for 1 s** (or hold three fingers on the screen for 2 s). If the song has changed,
MilkyTracker asks whether to save it. Hold 5 s longer to force-quit a hung MilkyTracker (unsaved work
is lost). The MPC software starts again by itself.

## Settings (top of `run.sh`)

| Setting | Default | Meaning |
| --- | --- | --- |
| `ROTATION` | 270 | Screen rotation (90 = upside down) |
| `SHARP` | 0 | 1 = whole-number scaling with crisp pixels and black borders |
| `KB_HEIGHT` | 300 | On-screen keyboard height (screen is 800 high) |
| `PAD_BASE` | 60 | MIDI note of pad 1 |
| `EXIT_NOTE`, `EXIT_HOLD_MS` | 0x51, 1000 | Quit button (STOP) and how long to hold it |
| `LOGS` | 0 | 1 = write the log files (for troubleshooting); 0 = no logs, sparing the SD card |

Audio: MPC main outs 1/2 at 44.1 kHz, 1024-sample buffer (Config > Audio to change).

## Troubleshooting

- Screen upside down: set `ROTATION=90` in `run.sh`.
- No sound: set `LOGS=1`, then look for `SDL:` / `ALSA` lines in `milkytracker-log.txt`. Config > Audio > Audio driver
  "ALSA" is an alternative (it also uses `plughw:0,0`).
- Power-cycling the MPC always brings it back.

## Licences

MilkyTracker: GPLv3 (`COPYING.txt`); source and build files: see `SOURCE.txt`. SDL: zlib licence.
