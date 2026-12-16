#!/bin/sh
# MilkyTracker launcher for the MPC Live III (MPC 3.11+, Launchers enhancement on).
# Stops the MPC software, runs MilkyTracker full screen, and restarts the MPC software when it closes.
# SAVE YOUR MPC PROJECT FIRST: stopping the MPC software discards unsaved changes.
#
# Quit: hold STOP for 1 s (or three fingers on the screen for 2 s). MilkyTracker asks to save a
# changed song first. Keep holding 5 s longer to force-quit if it ever hangs.
#
# Card layout (this folder = Launchers/MilkyTracker/ on the SD card):
#   bin/, lib/   the program (copied to RAM on each start: the card is mounted noexec)
#   home/        MilkyTracker's settings (home/.config/milkytracker/config; delete it to reset)
#   launch-log.txt, milkytracker-log.txt   (only with LOGS=1)
# File dialogs start in the "MilkyTracker" folder at the top of the card (Songs, Samples,
# Instruments, Exports); from there you can browse the whole card, MPC samples included.

# ---- settings -----------------------------------------------------------------------------------
ROTATION=270        # MPC Live III panel is portrait; 270 shows landscape the right way up
SHARP=0             # 1 = whole-number scaling only (black borders at some resolutions); 0 = fill the screen
                    # (resolution: Config > Layout inside MilkyTracker; default 640x400 = exactly 2x)
KB_HEIGHT=300       # on-screen keyboard height in screen pixels (screen is 800 high)
PAD_BASE=60         # MIDI note of pad 1 (60 = middle C); the +/- buttons change it by an octave
EXIT_NOTE=0x51      # STOP button
EXIT_HOLD_MS=1000
LOGS=0              # 1 = write launch-log.txt and milkytracker-log.txt (troubleshooting); 0 = no logs,
                    # to spare the SD card
# -------------------------------------------------------------------------------------------------

D="${AZ0X_SCRIPT_SRCDIR:-$(cd "$(dirname "$0")" && pwd)}"
CARD="$(dirname "$(dirname "$D")")"      # .../Launchers/MilkyTracker -> top of the card
WORK="$CARD/MilkyTracker"
T=/tmp/milkytracker
if [ "$LOGS" = 1 ]; then
	LOG="$D/launch-log.txt"; APPLOG="$D/milkytracker-log.txt"
	: > "$LOG"
else
	LOG=/dev/null; APPLOG=/dev/null
fi
exec >> "$LOG" 2>&1   # append mode: the exit helper writes to the same log
echo "MilkyTracker launch $(date)"

# one instance only
if ! mkdir /tmp/milkytracker.lock 2>/dev/null; then
	echo "already running"; exit 0
fi

restart_mpc() {
	rm -rf "$T" /tmp/milkytracker.lock
	sync
	echo "restarting MPC software"
	systemctl start acvs
}
trap restart_mpc EXIT

sync
systemctl stop acvs
sleep 1
rm -rf "$T"
mkdir -p "$T/bin" "$T/lib" "$D/home" "$WORK/Songs" "$WORK/Samples" "$WORK/Instruments" "$WORK/Exports"
cp "$D/bin/"* "$T/bin/" && cp -a "$D/lib/." "$T/lib/" || { echo "copy to /tmp failed"; exit 1; }
chmod 755 "$T/bin/"*

export LD_LIBRARY_PATH="$T/lib"
export HOME="$D/home"
export SDL_VIDEODRIVER=kmsdrm
export SDL_AUDIODRIVER=alsa
export AUDIODEV=plughw:0,0
export MPC_ROTATION="$ROTATION" MPC_SHARP="$SHARP" MPC_KB_HEIGHT="$KB_HEIGHT" MPC_PAD_BASE="$PAD_BASE"

cd "$WORK"
"$T/bin/milkytracker" -nosplash > "$APPLOG" 2>&1 &
PID=$!
echo "MilkyTracker pid $PID"
"$T/bin/mpc-exit-button" "$PID" "$EXIT_NOTE" "$EXIT_HOLD_MS" "$LOG" /dev/input/event2 &
wait "$PID"
echo "MilkyTracker exited with status $?"
