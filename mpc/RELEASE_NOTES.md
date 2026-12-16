MilkyTracker for the Akai MPC Live III (MPC 3.11+, Launchers enhancement).

**Install:** unzip, copy `Launchers/MilkyTracker/` to the root of the MPC's SD card (merge with an
existing `Launchers` folder, replacing the files), enable Enhancements, save your MPC project, then
start MilkyTracker from Launchers. Full instructions: `Launchers/MilkyTracker/README-MPC.md`.

**v1.2**
- No log files by default, to spare the SD card. Set `LOGS=1` at the top of
  `Launchers/MilkyTracker/run.sh` to turn them back on for troubleshooting. Old `launch-log.txt` and
  `milkytracker-log.txt` files can be deleted.

**v1.1**
- Bigger text: the default resolution is now 640x400, exactly 2x on the MPC's screen (25% larger than
  800x500, 20% larger than 720x480). Settings from v1.0 are switched to it once; pick another in
  Config > Layout (new "640x400 (MPC)" entry) and it is kept.
- Crisper scaling at other resolutions ("sharp bilinear": whole-number pixel doubling, then a smooth
  shrink).
- Touch: no more false "lost finger" resyncs at the end of a touch.

**v1.0**
- Full screen, scaled evenly (never stretched)
- Touch: tap/drag, SHIFT + tap = right click, two-finger drag = scroll, two-finger tap = keyboard
- On-screen keyboard (tracker shrinks above it): Shift/Ctrl/Alt/Caps, Fn for F1-F12, key repeat
- Pads play/enter notes; PLAY, STOP, REC, UNDO, LOAD, SAVE, wheel and arrows mapped
- Sample/instrument/song loading through MilkyTracker's own file browser; WAV export
- Hold STOP 1 s to quit (asks to save a changed song); the MPC software restarts

Source (GPLv3): this repository. Based on MilkyTracker master.
