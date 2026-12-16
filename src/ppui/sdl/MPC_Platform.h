/*
 *  MPC_Platform.h
 *
 *  Akai MPC Live III support for the SDL port of MilkyTracker (built with -DMPC).
 *
 *  - The tracker draws at its own resolution (default 800x500). The picture is scaled up evenly
 *    (never stretched) and rotated on the GPU for the MPC's portrait panel.
 *  - Touch is turned into mouse input: tap/drag = left button, MPC SHIFT held = right button,
 *    two-finger drag = scroll wheel, two-finger tap = show/hide the on-screen keyboard.
 *  - On-screen keyboard: the tracker shrinks evenly into the space above it.
 *  - MPC pads play/enter notes; transport and cursor buttons send tracker keys (ALSA sequencer).
 *
 *  This file is part of Milkytracker (GPLv3).
 */

#ifndef MPC_PLATFORM_H
#define MPC_PLATFORM_H

#ifdef MPC

#include <SDL.h>

namespace mpc
{
	// windowID used on synthetic key/text events (on-screen keyboard and MPC buttons)
	enum { SYNTH_WINDOW_ID = 0x4D5043 };

	// SDL_USEREVENT codes handled in SDL_Main.cpp
	enum
	{
		USER_NOTE_DOWN = 0x4D00,	// data1 = tracker note, data2 = volume
		USER_NOTE_UP,				// data1 = tracker note
		USER_INTERNAL				// handled by mpc::handleUserEvent
	};

	// display (called from PPDisplayDeviceFB)
	void initDisplay(SDL_Window* window, SDL_Renderer* renderer);
	void present(SDL_Renderer* renderer, SDL_Texture* tracker, int width, int height);

	// input (called from SDL_Main.cpp); returns true if the event was used up
	bool handleEvent(const SDL_Event& event);
	void handleUserEvent(const SDL_UserEvent& event);
	void tick();

	// extra modifier keys (SDL KMOD_*) in effect while a synthetic event is being handled
	unsigned int virtualMods();
	void beginEvent(const SDL_Event& event);
	void endEvent();

	// MPC buttons and pads
	void startMidi();
	void shutdown();
}

#endif // MPC

#endif
