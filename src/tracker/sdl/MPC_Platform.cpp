/*
 *  tracker/sdl/MPC_Platform.cpp
 *
 *  Akai MPC Live III support for the SDL port of MilkyTracker (built with -DMPC).
 *  See ppui/sdl/MPC_Platform.h for an overview.
 *
 *  Settings (environment variables, set by the launcher's run.sh):
 *    MPC_ROTATION     0, 90 or 270 (default: 270 when the screen is taller than wide, else 0)
 *    MPC_SHARP        1 = scale by whole numbers only, with hard pixel edges (black borders)
 *    MPC_KB_HEIGHT    height of the on-screen keyboard in screen pixels (default 300)
 *    MPC_PAD_BASE     MIDI note of pad 1 (default 60); +/- buttons shift it by an octave
 *    MPC_SCREENSHOT   debug: save the 40th frame (as the user sees it) to this BMP file
 *    MPC_TEST_KEYS    debug: keys to press at start-up, e.g. "ctrl+alt+i;ctrl+o"
 *
 *  This file is part of Milkytracker.
 *
 *  Milkytracker is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  Milkytracker is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Milkytracker.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifdef MPC

#include "MPC_Platform.h"
#include "BasicTypes.h"
#include "Graphics.h"
#include "Font.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

#ifdef MPC_HAVE_ALSA
#include <alsa/asoundlib.h>
#include <poll.h>
#include <pthread.h>
#endif

// from SDL_Main.cpp
void translateMouseDownEvent(pp_int32 mouseButton, pp_int32 localMouseX, pp_int32 localMouseY);
void translateMouseUpEvent(pp_int32 mouseButton, pp_int32 localMouseX, pp_int32 localMouseY);
void translateMouseMoveEvent(pp_uint32 mouseState, pp_int32 localMouseX, pp_int32 localMouseY);
void translateMouseWheelEvent(pp_int32 wheelX, pp_int32 wheelY);

namespace mpc
{

// ------------------------------------------------------------------------------------------------
// Settings and shared state
// ------------------------------------------------------------------------------------------------

enum InternalAction { ACTION_TOGGLE_KEYBOARD = 1, ACTION_REDRAW = 2 };

static int envInt(const char* name, int def)
{
	const char* v = getenv(name);
	return (v && *v) ? atoi(v) : def;
}

static std::atomic<bool> shiftHeld(false);		// MPC SHIFT button: touches become right clicks
static unsigned int synthMods = 0;				// modifiers of the synthetic event being handled
static unsigned int touchMods = 0;				// keyboard modifiers applied to a touch

static void pushInternal(int action)
{
	SDL_Event e;
	memset(&e, 0, sizeof(e));
	e.type = SDL_USEREVENT;
	e.user.code = USER_INTERNAL;
	e.user.data1 = reinterpret_cast<void*>(static_cast<intptr_t>(action));
	SDL_PushEvent(&e);
}

// Synthetic key press: KEYDOWN (+ TEXTINPUT for printable characters), optionally KEYUP.
static void pushKey(SDL_Keycode sym, unsigned int mods, bool down, char text = 0, bool repeat = false)
{
	SDL_Event e;
	memset(&e, 0, sizeof(e));
	e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
	e.key.timestamp = SDL_GetTicks();
	e.key.windowID = SYNTH_WINDOW_ID;
	e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
	e.key.repeat = repeat ? 1 : 0;
	e.key.keysym.sym = sym;
	e.key.keysym.scancode = SDL_GetScancodeFromKey(sym);
	e.key.keysym.mod = (Uint16)mods;
	SDL_PushEvent(&e);

	if (down && text && !(mods & (KMOD_CTRL | KMOD_ALT)))
	{
		SDL_Event t;
		memset(&t, 0, sizeof(t));
		t.type = SDL_TEXTINPUT;
		t.text.timestamp = e.key.timestamp;
		t.text.windowID = SYNTH_WINDOW_ID;
		t.text.text[0] = text;
		SDL_PushEvent(&t);
	}
}

static void tapKey(SDL_Keycode sym, unsigned int mods = 0)
{
	pushKey(sym, mods, true);
	pushKey(sym, mods, false);
}

unsigned int virtualMods()
{
	return synthMods | touchMods;
}

void beginEvent(const SDL_Event& event)
{
	if ((event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) && event.key.windowID == SYNTH_WINDOW_ID)
		synthMods = event.key.keysym.mod;
}

void endEvent()
{
	synthMods = 0;
}

// ------------------------------------------------------------------------------------------------
// Display: everything is drawn unrotated into a landscape target, which is then rotated on screen
// ------------------------------------------------------------------------------------------------

static SDL_Renderer* renderer = NULL;
static SDL_Texture* landscape = NULL;		// LW x LH render target
static int PW = 0, PH = 0;					// panel (window) size
static int LW = 0, LH = 0;					// landscape size
static int rotation = 0;					// 0, 90, 270 (clockwise, as SDL_RenderCopyEx)
static bool sharp = false;

static SDL_Texture* lastTracker = NULL;
static SDL_Texture* upscaled = NULL;		// tracker doubled/tripled with hard edges ("sharp bilinear")
static int upscaledW = 0, upscaledH = 0;
static int trackerW = 0, trackerH = 0;
static SDL_Rect trackerRect = { 0, 0, 0, 0 };	// where the tracker is drawn, landscape coordinates

// mouse cursor (only for a real mouse)
static bool cursorVisible = false;
static float cursorX = 0, cursorY = 0;		// landscape coordinates
static SDL_Texture* cursorTexture = NULL;
static bool relativeMouse = false;

// on-screen keyboard
static bool keyboardVisible = false;
static int KH = 300;						// keyboard height, landscape pixels
static SDL_Texture* keyboardTexture = NULL;
static SDL_Surface* keyboardSurface = NULL;
static bool keyboardDirty = true;
static void drawKeyboard();

static void computeLayout()
{
	int areaW = LW, areaH = LH - (keyboardVisible ? KH : 0);
	if (trackerW <= 0 || trackerH <= 0)
		return;
	float s = SDL_min((float)areaW / trackerW, (float)areaH / trackerH);
	if (sharp && s >= 1.0f)
		s = floorf(s);
	int w = (int)(trackerW * s + 0.5f), h = (int)(trackerH * s + 0.5f);
	trackerRect.x = (areaW - w) / 2;
	trackerRect.y = (areaH - h) / 2;
	trackerRect.w = w;
	trackerRect.h = h;
}

static void buildCursor()
{
	static const char* art[] = {
		"X..........", "XX.........", "XOX........", "XOOX.......", "XOOOX......", "XOOOOX.....",
		"XOOOOOX....", "XOOOOOOX...", "XOOOOOOOX..", "XOOOOOOOOX.", "XOOOOOXXXXX", "XOOXOOX....",
		"XOX.XOOX...", "XX..XOOX...", "X....XOOX..", ".....XOOX..", "......XX..." };
	const int w = 11, h = 17;
	Uint32 pixels[w * h];
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			pixels[y * w + x] = art[y][x] == 'X' ? 0xFF000000 : art[y][x] == 'O' ? 0xFFFFFFFF : 0;
	cursorTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
	if (cursorTexture)
	{
		SDL_UpdateTexture(cursorTexture, NULL, pixels, w * 4);
		SDL_SetTextureBlendMode(cursorTexture, SDL_BLENDMODE_BLEND);
	}
}

void initDisplay(SDL_Window* window, SDL_Renderer* r)
{
	renderer = r;
	if (SDL_GetRendererOutputSize(r, &PW, &PH) != 0 || PW <= 0 || PH <= 0)
		SDL_GetWindowSize(window, &PW, &PH);

	rotation = envInt("MPC_ROTATION", PH > PW ? 270 : 0);
	if (rotation != 90 && rotation != 270)
		rotation = 0;
	LW = rotation ? PH : PW;
	LH = rotation ? PW : PH;
	sharp = envInt("MPC_SHARP", 0) != 0;
	KH = SDL_clamp(envInt("MPC_KB_HEIGHT", 300), 150, LH / 2);
	KH &= ~1;

	landscape = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, LW, LH);
	if (!landscape)
		fprintf(stderr, "MPC: cannot create %dx%d render target: %s\n", LW, LH, SDL_GetError());
	else
		SDL_SetTextureScaleMode(landscape, SDL_ScaleModeNearest);

	buildCursor();
	SDL_ShowCursor(SDL_DISABLE);
	fprintf(stderr, "MPC: screen %dx%d, rotation %d, landscape %dx%d, keyboard height %d%s\n",
			PW, PH, rotation, LW, LH, KH, sharp ? ", sharp scaling" : "");
}

void present(SDL_Renderer* r, SDL_Texture* tracker, int width, int height)
{
	if (!r || !tracker)
		return;
	renderer = r;
	lastTracker = tracker;
	if (width != trackerW || height != trackerH)
	{
		trackerW = width;
		trackerH = height;
		fprintf(stderr, "MPC: tracker resolution %dx%d\n", width, height);
	}
	computeLayout();

	// Sharp bilinear: blow the tracker up by a whole number with hard pixel edges, then shrink that
	// smoothly to the final size. Small pixel fonts stay crisp instead of being blurred.
	SDL_Texture* source = tracker;
	int k = (int)ceilf((float)trackerRect.w / trackerW - 0.001f);
	bool integer = trackerRect.w == trackerW * k && trackerRect.h == trackerH * k;
	SDL_SetTextureScaleMode(tracker, SDL_ScaleModeNearest);
	if (!sharp && !integer && k >= 2)
	{
		if (!upscaled || upscaledW != trackerW * k || upscaledH != trackerH * k)
		{
			if (upscaled)
				SDL_DestroyTexture(upscaled);
			upscaledW = trackerW * k;
			upscaledH = trackerH * k;
			upscaled = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, upscaledW, upscaledH);
			if (upscaled)
				SDL_SetTextureScaleMode(upscaled, SDL_ScaleModeLinear);
			fprintf(stderr, "MPC: sharp scaling via %dx%d\n", upscaledW, upscaledH);
		}
		if (upscaled && SDL_SetRenderTarget(r, upscaled) == 0)
		{
			SDL_RenderCopy(r, tracker, NULL, NULL);
			source = upscaled;
		}
	}
	else if (!sharp && !integer)
		SDL_SetTextureScaleMode(tracker, SDL_ScaleModeLinear);	// shrinking (tracker larger than screen)

	if (landscape)
		SDL_SetRenderTarget(r, landscape);
	SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
	SDL_RenderClear(r);
	SDL_RenderCopy(r, source, NULL, &trackerRect);

	if (keyboardVisible)
	{
		drawKeyboard();
		if (keyboardTexture)
		{
			SDL_Rect kr = { 0, LH - KH, LW, KH };
			SDL_RenderCopy(r, keyboardTexture, NULL, &kr);
		}
	}

	if (cursorVisible && cursorTexture)
	{
		SDL_Rect cr = { (int)cursorX, (int)cursorY, 16, 25 };
		SDL_RenderCopy(r, cursorTexture, NULL, &cr);
	}

	static int frames = 0;
	if (++frames == 40 && getenv("MPC_SCREENSHOT"))
	{
		// debug: save what the user sees (landscape, before rotation) as a BMP
		SDL_Surface* shot = SDL_CreateRGBSurfaceWithFormat(0, LW, LH, 32, SDL_PIXELFORMAT_ARGB8888);
		if (shot && SDL_RenderReadPixels(r, NULL, SDL_PIXELFORMAT_ARGB8888, shot->pixels, shot->pitch) == 0)
			SDL_SaveBMP(shot, getenv("MPC_SCREENSHOT"));
		SDL_FreeSurface(shot);
	}

	if (landscape)
	{
		SDL_SetRenderTarget(r, NULL);
		SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
		SDL_RenderClear(r);
		SDL_Rect dst = { (PW - LW) / 2, (PH - LH) / 2, LW, LH };
		SDL_RenderCopyEx(r, landscape, NULL, &dst, (double)rotation, NULL, SDL_FLIP_NONE);
	}
	SDL_RenderPresent(r);
}

static void redraw()
{
	if (renderer && lastTracker)
		present(renderer, lastTracker, trackerW, trackerH);
}

// panel (window) pixel -> landscape pixel
static void panelToLandscape(float px, float py, float& X, float& Y)
{
	switch (rotation)
	{
		case 270: X = PH - 1 - py; Y = px; break;
		case 90:  X = py; Y = PW - 1 - px; break;
		default:  X = px; Y = py; break;
	}
}

// landscape pixel -> tracker pixel (clamped to the tracker)
static void landscapeToTracker(float X, float Y, int& x, int& y)
{
	if (trackerRect.w <= 0 || trackerRect.h <= 0)
	{
		x = (int)X; y = (int)Y;
		return;
	}
	x = (int)((X - trackerRect.x) * trackerW / trackerRect.w);
	y = (int)((Y - trackerRect.y) * trackerH / trackerRect.h);
	x = SDL_clamp(x, 0, trackerW - 1);
	y = SDL_clamp(y, 0, trackerH - 1);
}

// ------------------------------------------------------------------------------------------------
// On-screen keyboard
// ------------------------------------------------------------------------------------------------

enum KeyKind { K_NORMAL, K_SHIFT, K_CTRL, K_ALT, K_CAPS, K_FN, K_HIDE };

struct Key
{
	const char* label;		// normal label; for characters, the character itself
	const char* shifted;	// label with shift (characters), or NULL
	SDL_Keycode sym;
	const char* fnLabel;	// label in the Fn layer, or NULL = same key
	SDL_Keycode fnSym;
	float units;
	KeyKind kind;
	bool repeats;
	SDL_Rect rect;			// keyboard texture coordinates (filled by layoutKeyboard)
};

#define CH(c, s, k) { c, s, k, NULL, 0, 1.0f, K_NORMAL, false, {0,0,0,0} }
#define FNK(c, s, k, fl, fk) { c, s, k, fl, fk, 1.0f, K_NORMAL, false, {0,0,0,0} }
#define SP(l, k, u, rep) { l, NULL, k, NULL, 0, u, K_NORMAL, rep, {0,0,0,0} }
#define MOD(l, kind, u) { l, NULL, 0, NULL, 0, u, kind, false, {0,0,0,0} }

static Key row0[] = {
	SP("Esc", SDLK_ESCAPE, 1.0f, false),
	FNK("1", "!", SDLK_1, "F1", SDLK_F1), FNK("2", "@", SDLK_2, "F2", SDLK_F2), FNK("3", "#", SDLK_3, "F3", SDLK_F3),
	FNK("4", "$", SDLK_4, "F4", SDLK_F4), FNK("5", "%", SDLK_5, "F5", SDLK_F5), FNK("6", "^", SDLK_6, "F6", SDLK_F6),
	FNK("7", "&", SDLK_7, "F7", SDLK_F7), FNK("8", "*", SDLK_8, "F8", SDLK_F8), FNK("9", "(", SDLK_9, "F9", SDLK_F9),
	FNK("0", ")", SDLK_0, "F10", SDLK_F10), FNK("-", "_", SDLK_MINUS, "F11", SDLK_F11), FNK("=", "+", SDLK_EQUALS, "F12", SDLK_F12),
	SP("Bksp", SDLK_BACKSPACE, 2.0f, true) };
static Key row1[] = {
	SP("Tab", SDLK_TAB, 1.5f, false),
	FNK("q", "Q", SDLK_q, "Home", SDLK_HOME), FNK("w", "W", SDLK_w, "End", SDLK_END), FNK("e", "E", SDLK_e, "PgUp", SDLK_PAGEUP),
	FNK("r", "R", SDLK_r, "PgDn", SDLK_PAGEDOWN), FNK("t", "T", SDLK_t, "Ins", SDLK_INSERT),
	CH("y", "Y", SDLK_y), CH("u", "U", SDLK_u), CH("i", "I", SDLK_i), CH("o", "O", SDLK_o), CH("p", "P", SDLK_p),
	CH("[", "{", SDLK_LEFTBRACKET), CH("]", "}", SDLK_RIGHTBRACKET),
	{ "\\", "|", SDLK_BACKSLASH, NULL, 0, 1.5f, K_NORMAL, false, {0,0,0,0} } };
static Key row2[] = {
	MOD("Caps", K_CAPS, 1.75f),
	CH("a", "A", SDLK_a), CH("s", "S", SDLK_s), CH("d", "D", SDLK_d), CH("f", "F", SDLK_f), CH("g", "G", SDLK_g),
	CH("h", "H", SDLK_h), CH("j", "J", SDLK_j), CH("k", "K", SDLK_k), CH("l", "L", SDLK_l),
	CH(";", ":", SDLK_SEMICOLON), CH("'", "\"", SDLK_QUOTE),
	SP("Enter", SDLK_RETURN, 2.25f, false) };
static Key row3[] = {
	MOD("Shift", K_SHIFT, 2.25f),
	CH("z", "Z", SDLK_z), CH("x", "X", SDLK_x), CH("c", "C", SDLK_c), CH("v", "V", SDLK_v), CH("b", "B", SDLK_b),
	CH("n", "N", SDLK_n), CH("m", "M", SDLK_m), CH(",", "<", SDLK_COMMA), CH(".", ">", SDLK_PERIOD), CH("/", "?", SDLK_SLASH),
	SP("Up", SDLK_UP, 1.0f, true),
	SP("Del", SDLK_DELETE, 1.75f, true) };
static Key row4[] = {
	MOD("Fn", K_FN, 1.5f), MOD("Ctrl", K_CTRL, 1.5f), MOD("Alt", K_ALT, 1.5f),
	CH("`", "~", SDLK_BACKQUOTE),
	{ "Space", NULL, SDLK_SPACE, NULL, 0, 5.0f, K_NORMAL, false, {0,0,0,0} },
	SP("Lt", SDLK_LEFT, 1.0f, true), SP("Dn", SDLK_DOWN, 1.0f, true), SP("Rt", SDLK_RIGHT, 1.0f, true),
	MOD("Hide", K_HIDE, 1.5f) };

struct Row { Key* keys; int count; };
static Row rows[] = {
	{ row0, (int)(sizeof(row0) / sizeof(Key)) }, { row1, (int)(sizeof(row1) / sizeof(Key)) },
	{ row2, (int)(sizeof(row2) / sizeof(Key)) }, { row3, (int)(sizeof(row3) / sizeof(Key)) },
	{ row4, (int)(sizeof(row4) / sizeof(Key)) } };
static const int NUM_ROWS = 5;

static int KWH = 0, KHH = 0;				// keyboard texture size (half resolution, scaled 2x)
static bool latchShift = false, latchCtrl = false, latchAlt = false, capsLock = false, fnLayer = false;
static Key* pressedKey = NULL;
static SDL_Keycode pressedSym = 0;
static unsigned int pressedMods = 0;
static Uint32 repeatAt = 0;

static void layoutKeyboard()
{
	KWH = LW / 2;
	KHH = KH / 2;
	const int margin = 2;
	float unit = (KWH - 2.0f * margin) / 15.0f;
	int rowH = (KHH - 2 * margin) / NUM_ROWS;
	for (int r = 0; r < NUM_ROWS; r++)
	{
		float x = (float)margin;
		for (int i = 0; i < rows[r].count; i++)
		{
			Key& k = rows[r].keys[i];
			int x1 = (int)(x + 0.5f), x2 = (int)(x + k.units * unit + 0.5f);
			k.rect.x = x1 + 1;
			k.rect.y = margin + r * rowH + 1;
			k.rect.w = x2 - x1 - 2;
			k.rect.h = rowH - 2;
			x += k.units * unit;
		}
	}
}

static bool isLetter(const Key& k)
{
	return k.kind == K_NORMAL && k.sym >= SDLK_a && k.sym <= SDLK_z;
}

static bool keyLatched(const Key& k)
{
	switch (k.kind)
	{
		case K_SHIFT: return latchShift;
		case K_CTRL: return latchCtrl;
		case K_ALT: return latchAlt;
		case K_CAPS: return capsLock;
		case K_FN: return fnLayer;
		default: return false;
	}
}

static const char* keyLabel(const Key& k)
{
	if (fnLayer && k.fnLabel)
		return k.fnLabel;
	if (k.shifted)
	{
		bool shift = latchShift;
		if (isLetter(k) && capsLock)
			shift = !shift;
		return shift ? k.shifted : k.label;
	}
	return k.label;
}

static void drawKeyboard()
{
	if (!keyboardDirty && keyboardTexture)
		return;
	if (!keyboardSurface)
	{
		layoutKeyboard();
		keyboardSurface = SDL_CreateRGBSurfaceWithFormat(0, KWH, KHH, 32, SDL_PIXELFORMAT_ARGB8888);
		keyboardTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, KWH, KHH);
		if (!keyboardSurface || !keyboardTexture)
		{
			fprintf(stderr, "MPC: cannot create keyboard: %s\n", SDL_GetError());
			return;
		}
		SDL_SetTextureScaleMode(keyboardTexture, SDL_ScaleModeNearest);
		SDL_SetTextureBlendMode(keyboardTexture, SDL_BLENDMODE_NONE);
	}

	SDL_LockSurface(keyboardSurface);
	PPGraphics_32bpp_generic g(KWH, KHH, keyboardSurface->pitch, keyboardSurface->pixels);
	g.setComponentBitpositions(keyboardSurface->format->Rshift, keyboardSurface->format->Gshift,
							   keyboardSurface->format->Bshift);
	g.setFullRect();
	g.setFont(PPFont::getFont(PPFont::FONT_SYSTEM));
	g.setColor(0x10, 0x14, 0x1C);
	g.fill();

	for (int r = 0; r < NUM_ROWS; r++)
	{
		for (int i = 0; i < rows[r].count; i++)
		{
			Key& k = rows[r].keys[i];
			bool lit = keyLatched(k) || &k == pressedKey;
			bool special = k.kind != K_NORMAL || !k.shifted;
			PPRect rc(k.rect.x, k.rect.y, k.rect.x + k.rect.w, k.rect.y + k.rect.h);
			if (lit)
				g.setColor(0xF0, 0xB0, 0x40);
			else if (special)
				g.setColor(0x34, 0x40, 0x58);
			else
				g.setColor(0x4C, 0x5C, 0x7C);
			g.fill(rc);
			// light top edge, dark bottom edge
			g.setColor(lit ? 0xFF : 0x70, lit ? 0xD8 : 0x80, lit ? 0x80 : 0xA0);
			g.drawHLine(rc.x1, rc.x2, rc.y1);
			g.setColor(0x08, 0x0A, 0x10);
			g.drawHLine(rc.x1, rc.x2, rc.y2 - 1);

			const char* label = keyLabel(k);
			int tw = (int)strlen(label) * 8;
			if (lit)
				g.setColor(0x10, 0x10, 0x10);
			else
				g.setColor(0xF0, 0xF0, 0xF0);
			g.drawString(label, k.rect.x + (k.rect.w - tw) / 2, k.rect.y + (k.rect.h - 8) / 2);
		}
	}
	SDL_UnlockSurface(keyboardSurface);
	SDL_UpdateTexture(keyboardTexture, NULL, keyboardSurface->pixels, keyboardSurface->pitch);
	keyboardDirty = false;
}

static void setKeyboardVisible(bool visible)
{
	if (visible == keyboardVisible)
		return;
	keyboardVisible = visible;
	keyboardDirty = true;
	if (!visible)
		latchShift = latchCtrl = latchAlt = fnLayer = false;
	fprintf(stderr, "MPC: on-screen keyboard %s\n", visible ? "shown" : "hidden");
	redraw();
}

static Key* keyAt(float X, float Y)
{
	if (KWH <= 0)
		layoutKeyboard();
	int x = (int)(X * KWH / LW);
	int y = (int)((Y - (LH - KH)) * KHH / KH);
	for (int r = 0; r < NUM_ROWS; r++)
		for (int i = 0; i < rows[r].count; i++)
		{
			const SDL_Rect& rc = rows[r].keys[i].rect;
			if (x >= rc.x - 1 && x <= rc.x + rc.w + 1 && y >= rc.y - 1 && y <= rc.y + rc.h + 1)
				return &rows[r].keys[i];
		}
	return NULL;
}

static unsigned int latchedMods()
{
	unsigned int m = 0;
	if (latchShift) m |= KMOD_LSHIFT;
	if (latchCtrl) m |= KMOD_LCTRL;
	if (latchAlt) m |= KMOD_LALT;
	return m;
}

static void keyboardPress(Key* k)
{
	switch (k->kind)
	{
		case K_SHIFT: latchShift = !latchShift; break;
		case K_CTRL: latchCtrl = !latchCtrl; break;
		case K_ALT: latchAlt = !latchAlt; break;
		case K_CAPS: capsLock = !capsLock; break;
		case K_FN: fnLayer = !fnLayer; break;
		case K_HIDE: setKeyboardVisible(false); return;
		case K_NORMAL:
		{
			SDL_Keycode sym = (fnLayer && k->fnLabel) ? k->fnSym : k->sym;
			unsigned int mods = latchedMods();
			char text = 0;
			if (!(fnLayer && k->fnLabel))
			{
				if (sym == SDLK_SPACE)
					text = ' ';
				else if (k->shifted)
				{
					bool shift = latchShift;
					if (isLetter(*k) && capsLock)
						shift = !shift;
					text = (shift ? k->shifted : k->label)[0];
				}
			}
			pushKey(sym, mods, true, text);
			pressedSym = sym;
			pressedMods = mods;
			repeatAt = k->repeats ? SDL_GetTicks() + 400 : 0;
			latchShift = latchCtrl = latchAlt = false;	// one-shot modifiers
			break;
		}
	}
	pressedKey = k;
	keyboardDirty = true;
	redraw();
}

static void keyboardRelease()
{
	if (!pressedKey)
		return;
	if (pressedKey->kind == K_NORMAL)
		pushKey(pressedSym, pressedMods, false);
	pressedKey = NULL;
	repeatAt = 0;
	keyboardDirty = true;
	redraw();
}

// ------------------------------------------------------------------------------------------------
// Touch -> mouse
// ------------------------------------------------------------------------------------------------

enum TouchState { T_IDLE, T_PENDING, T_PRESSED, T_KEY, T_GESTURE, T_WAIT };

struct Finger { SDL_FingerID id; float x, y; bool used; };
static Finger fingers[10];
static int fingerCount = 0;
static SDL_TouchID lastTouchId = 0;

static TouchState touchState = T_IDLE;
static SDL_FingerID primaryId = 0;
static float startX = 0, startY = 0, curX = 0, curY = 0;	// primary finger, landscape
static Uint32 downTime = 0;
static int pressedButton = 0;

static int gestureMaxFingers = 0;
static float gestureStartCY = 0, gestureLastCY = 0, gestureTravel = 0;
static float scrollAccum = 0;

static const Uint32 PRESS_DELAY_MS = 80;	// lets a second finger turn a touch into a gesture
static const float MOVE_THRESHOLD = 10.0f;	// landscape pixels
static const float SCROLL_STEP = 24.0f;

static Finger* findFinger(SDL_FingerID id)
{
	for (int i = 0; i < 10; i++)
		if (fingers[i].used && fingers[i].id == id)
			return &fingers[i];
	return NULL;
}

static void centroid(float& cx, float& cy)
{
	cx = cy = 0;
	int n = 0;
	for (int i = 0; i < 10; i++)
		if (fingers[i].used)
		{
			cx += fingers[i].x; cy += fingers[i].y; n++;
		}
	if (n)
	{
		cx /= n; cy /= n;
	}
}

static Uint32 lastTapTime = 0;
static float lastTapX = -1000, lastTapY = -1000;

static void sendPress()
{
	// MilkyTracker needs a double click within 4 pixels; fingers are less exact, so a second
	// tap close to the first is moved onto it
	Uint32 now = SDL_GetTicks();
	if (now - lastTapTime < 500 && fabsf(startX - lastTapX) < 24 && fabsf(startY - lastTapY) < 24)
	{
		curX += lastTapX - startX;
		curY += lastTapY - startY;
		startX = lastTapX;
		startY = lastTapY;
	}
	lastTapTime = now;
	lastTapX = startX;
	lastTapY = startY;

	int x, y;
	landscapeToTracker(startX, startY, x, y);
	pressedButton = shiftHeld ? 3 : 1;
	touchMods = latchedMods();
	translateMouseDownEvent(pressedButton, x, y);
	if (curX != startX || curY != startY)
	{
		landscapeToTracker(curX, curY, x, y);
		translateMouseMoveEvent(pressedButton == 3 ? SDL_BUTTON_RMASK : SDL_BUTTON_LMASK, x, y);
	}
	touchState = T_PRESSED;
}

static void sendRelease()
{
	int x, y;
	landscapeToTracker(curX, curY, x, y);
	translateMouseUpEvent(pressedButton, x, y);
	if (touchMods)
	{
		// modifiers latched on the on-screen keyboard apply to one touch
		touchMods = 0;
		latchShift = latchCtrl = latchAlt = false;
		keyboardDirty = true;
		if (keyboardVisible)
			redraw();
	}
}

static void fingerDown(const SDL_TouchFingerEvent& f, float X, float Y)
{
	Finger* slot = NULL;
	for (int i = 0; i < 10 && !slot; i++)
		if (!fingers[i].used)
			slot = &fingers[i];
	if (!slot)
		return;
	slot->used = true;
	slot->id = f.fingerId;
	slot->x = X;
	slot->y = Y;
	fingerCount++;
	if (cursorVisible)
	{
		cursorVisible = false;
		redraw();
	}

	if (fingerCount == 1 && (touchState == T_IDLE || touchState == T_WAIT))
	{
		primaryId = f.fingerId;
		startX = curX = X;
		startY = curY = Y;
		downTime = SDL_GetTicks();
		if (keyboardVisible && Y >= LH - KH)
		{
			Key* k = keyAt(X, Y);
			touchState = T_KEY;
			if (k)
				keyboardPress(k);
		}
		else
			touchState = T_PENDING;
		return;
	}

	if (touchState == T_PENDING && SDL_GetTicks() - downTime < 250)
	{
		// second finger arrived before the press was sent: two-finger gesture
		touchState = T_GESTURE;
		gestureMaxFingers = fingerCount;
		float cx;
		centroid(cx, gestureStartCY);
		gestureLastCY = gestureStartCY;
		gestureTravel = 0;
		scrollAccum = 0;
		return;
	}
	if (touchState == T_GESTURE)
		gestureMaxFingers = SDL_max(gestureMaxFingers, fingerCount);
	// extra fingers during a press or key press are ignored
}

static void fingerMotion(const SDL_TouchFingerEvent& f, float X, float Y)
{
	Finger* fg = findFinger(f.fingerId);
	if (!fg)
		return;
	fg->x = X;
	fg->y = Y;

	if (f.fingerId == primaryId)
	{
		curX = X;
		curY = Y;
		if (touchState == T_PENDING)
		{
			if (fabsf(X - startX) > MOVE_THRESHOLD || fabsf(Y - startY) > MOVE_THRESHOLD)
				sendPress();
			return;
		}
		if (touchState == T_PRESSED)
		{
			int x, y;
			landscapeToTracker(X, Y, x, y);
			translateMouseMoveEvent(pressedButton == 3 ? SDL_BUTTON_RMASK : SDL_BUTTON_LMASK, x, y);
			return;
		}
	}

	if (touchState == T_GESTURE)
	{
		float cx, cy;
		centroid(cx, cy);
		float dy = cy - gestureLastCY;
		gestureLastCY = cy;
		gestureTravel = SDL_max(gestureTravel, fabsf(cy - gestureStartCY));
		scrollAccum += dy;
		int x, y;
		landscapeToTracker(cx, cy, x, y);
		bool moved = false;
		while (fabsf(scrollAccum) >= SCROLL_STEP)
		{
			int dir = scrollAccum > 0 ? 1 : -1;	// fingers down -> content follows -> scroll up
			scrollAccum -= dir * SCROLL_STEP;
			if (!moved)
			{
				translateMouseMoveEvent(0, x, y);	// wheel events use the last mouse position
				moved = true;
			}
			translateMouseWheelEvent(0, dir);
		}
	}
}

static void fingerUp(const SDL_TouchFingerEvent& f, float X, float Y)
{
	Finger* fg = findFinger(f.fingerId);
	if (!fg)
		return;
	fg->used = false;
	fingerCount--;

	if (f.fingerId == primaryId)
	{
		curX = X;
		curY = Y;
		switch (touchState)
		{
			case T_PENDING:		// quick tap
				sendPress();
				sendRelease();
				touchState = fingerCount ? T_WAIT : T_IDLE;
				break;
			case T_PRESSED:
				sendRelease();
				touchState = fingerCount ? T_WAIT : T_IDLE;
				break;
			case T_KEY:
				keyboardRelease();
				touchState = fingerCount ? T_WAIT : T_IDLE;
				break;
			default:
				break;
		}
	}

	if (fingerCount == 0)
	{
		if (touchState == T_GESTURE && gestureMaxFingers == 2 && gestureTravel < 2 * MOVE_THRESHOLD &&
			SDL_GetTicks() - downTime < 500)
			setKeyboardVisible(!keyboardVisible);
		touchState = T_IDLE;
	}
}

// If SDL lost a "finger up" (two fingers lifted together sometimes arrive as one), clean up.
static void resyncFingers()
{
	if (fingerCount <= 0 || !lastTouchId)
		return;
	if (SDL_GetTouchDeviceType(lastTouchId) == SDL_TOUCH_DEVICE_INVALID)
		return;		// not a real touch device (synthetic events)
	static Uint32 mismatchSince = 0;
	if (SDL_GetNumTouchFingers(lastTouchId) > 0)
	{
		mismatchSince = 0;
		return;
	}
	// SDL's finger list is updated before its queued "finger up" events reach us: only a
	// mismatch that lasts is a lost event
	Uint32 now = SDL_GetTicks();
	if (!mismatchSince)
	{
		mismatchSince = now;
		return;
	}
	if (now - mismatchSince < 300)
		return;
	mismatchSince = 0;
	for (int i = 0; i < 10; i++)
		if (fingers[i].used)
		{
			SDL_TouchFingerEvent f;
			memset(&f, 0, sizeof(f));
			f.fingerId = fingers[i].id;
			fprintf(stderr, "MPC: lost finger up, resyncing\n");
			fingerUp(f, fingers[i].id == primaryId ? curX : fingers[i].x, fingers[i].id == primaryId ? curY : fingers[i].y);
		}
	fingerCount = 0;
}

// ------------------------------------------------------------------------------------------------
// Event hooks
// ------------------------------------------------------------------------------------------------

bool handleEvent(const SDL_Event& event)
{
	switch (event.type)
	{
		case SDL_FINGERDOWN:
		case SDL_FINGERMOTION:
		case SDL_FINGERUP:
		{
			const SDL_TouchFingerEvent& f = event.tfinger;
			lastTouchId = f.touchId;
			float X, Y;
			panelToLandscape(f.x * PW, f.y * PH, X, Y);
			if (event.type == SDL_FINGERDOWN)
				fingerDown(f, X, Y);
			else if (event.type == SDL_FINGERMOTION)
				fingerMotion(f, X, Y);
			else
				fingerUp(f, X, Y);
			return true;
		}

		case SDL_MOUSEMOTION:
		{
			if (event.motion.which == SDL_TOUCH_MOUSEID)
				return true;
			if (!relativeMouse)
			{
				// a real mouse: use relative motion so its movement can be rotated freely
				relativeMouse = SDL_SetRelativeMouseMode(SDL_TRUE) == 0;
				cursorX = LW / 2.0f;
				cursorY = LH / 2.0f;
			}
			float dx = (float)event.motion.xrel, dy = (float)event.motion.yrel;
			if (!relativeMouse)
			{
				float X, Y;
				panelToLandscape((float)event.motion.x, (float)event.motion.y, X, Y);
				cursorX = X;
				cursorY = Y;
			}
			else
			{
				// relative mode gives the mouse's own deltas (right/down as the user moves it), which
				// already match the landscape picture the user sees: no rotation needed
				cursorX += dx;
				cursorY += dy;
			}
			cursorX = SDL_clamp(cursorX, 0.0f, (float)(LW - 1));
			cursorY = SDL_clamp(cursorY, 0.0f, (float)(LH - 1));
			cursorVisible = true;
			int x, y;
			landscapeToTracker(cursorX, cursorY, x, y);
			Uint32 state = event.motion.state & (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK | SDL_BUTTON_MMASK);
			translateMouseMoveEvent(state, x, y);
			redraw();
			return true;
		}

		case SDL_MOUSEBUTTONDOWN:
		case SDL_MOUSEBUTTONUP:
		{
			if (event.button.which == SDL_TOUCH_MOUSEID)
				return true;
			if (keyboardVisible && cursorY >= LH - KH)
			{
				// a mouse click on the on-screen keyboard
				if (event.type == SDL_MOUSEBUTTONDOWN)
				{
					Key* k = keyAt(cursorX, cursorY);
					if (k)
						keyboardPress(k);
				}
				else
					keyboardRelease();
				return true;
			}
			int x, y;
			landscapeToTracker(cursorX, cursorY, x, y);
			if (event.type == SDL_MOUSEBUTTONDOWN)
				translateMouseDownEvent(event.button.button, x, y);
			else
				translateMouseUpEvent(event.button.button, x, y);
			return true;
		}

		case SDL_MOUSEWHEEL:
			return event.wheel.which == SDL_TOUCH_MOUSEID;

		default:
			return false;
	}
}

void handleUserEvent(const SDL_UserEvent& event)
{
	if (event.code != USER_INTERNAL)
		return;
	switch ((int)reinterpret_cast<intptr_t>(event.data1))
	{
		case ACTION_TOGGLE_KEYBOARD:
			setKeyboardVisible(!keyboardVisible);
			break;
		case ACTION_REDRAW:
			redraw();
			break;
	}
}

void tick()
{
	Uint32 now = SDL_GetTicks();
	if (touchState == T_PENDING && now - downTime >= PRESS_DELAY_MS)
		sendPress();
	if (pressedKey && repeatAt && (Sint32)(now - repeatAt) >= 0)
	{
		pushKey(pressedSym, pressedMods, true, 0, true);
		repeatAt = now + 60;
	}
	resyncFingers();
}

// ------------------------------------------------------------------------------------------------
// MPC buttons and pads (ALSA sequencer)
// ------------------------------------------------------------------------------------------------

// debug: MPC_TEST_KEYS="ctrl+alt+i;o" presses these keys at start-up (for screenshots)
static void pushTestKeys()
{
	const char* spec = getenv("MPC_TEST_KEYS");
	if (!spec)
		return;
	char buf[256];
	snprintf(buf, sizeof(buf), "%s", spec);
	for (char* tok = strtok(buf, ";"); tok; tok = strtok(NULL, ";"))
	{
		unsigned int mods = 0;
		char* name = tok;
		for (char* plus; (plus = strchr(name, '+')) != NULL; name = plus + 1)
		{
			*plus = 0;
			if (!strcasecmp(name, "ctrl")) mods |= KMOD_LCTRL;
			else if (!strcasecmp(name, "alt")) mods |= KMOD_LALT;
			else if (!strcasecmp(name, "shift")) mods |= KMOD_LSHIFT;
		}
		SDL_Keycode k = SDL_GetKeyFromName(name);
		if (k != SDLK_UNKNOWN)
			tapKey(k, mods);
	}
}

static void pushNote(int midiNote, int volume, bool down)
{
	// MilkyTracker's MIDI input plays MIDI note n as tracker note n - 12
	int note = SDL_clamp(midiNote - 12, 1, 119);
	SDL_Event e;
	memset(&e, 0, sizeof(e));
	e.type = SDL_USEREVENT;
	e.user.code = down ? USER_NOTE_DOWN : USER_NOTE_UP;
	e.user.data1 = reinterpret_cast<void*>(static_cast<intptr_t>(note));
	e.user.data2 = reinterpret_cast<void*>(static_cast<intptr_t>(volume));
	SDL_PushEvent(&e);
}

#ifdef MPC_HAVE_ALSA

static pthread_t midiThread;
static std::atomic<bool> midiRunning(false);
static snd_seq_t* seq = NULL;
static int myPort = -1;
static bool mpcClient[256];				// sequencer clients that are the MPC's own controls
static int padBase = 60;				// MIDI note of pad 1
static int padNote[16];					// note each held pad is playing (-1 = none)
static int logged = 0;

// Pad number (0-15, as the MPC numbers pads 1-16) for a pad note on channel 10
static int padIndex(int note)
{
	static const int padNotes[16] = {
		0x25, 0x24, 0x2A, 0x52, 0x28, 0x26, 0x2E, 0x2C, 0x30, 0x2F, 0x2D, 0x2B, 0x31, 0x37, 0x33, 0x35 };
	for (int i = 0; i < 16; i++)
		if (padNotes[i] == note)
			return i;
	return -1;
}

static void connectPort(int client, int port)
{
	if (client == snd_seq_client_id(seq) || client == SND_SEQ_CLIENT_SYSTEM)
		return;
	snd_seq_client_info_t* ci;
	snd_seq_port_info_t* pi;
	snd_seq_client_info_alloca(&ci);
	snd_seq_port_info_alloca(&pi);
	if (snd_seq_get_any_client_info(seq, client, ci) < 0 || snd_seq_get_any_port_info(seq, client, port, pi) < 0)
		return;
	const char* name = snd_seq_client_info_get_name(ci);
	if (strstr(name, "Midi Through") || strstr(name, "mpc-exit-button"))
		return;
	unsigned caps = snd_seq_port_info_get_capability(pi);
	unsigned need = SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ;
	if ((caps & need) != need || (caps & SND_SEQ_PORT_CAP_NO_EXPORT))
		return;
	if (client < 256)
		mpcClient[client] = strstr(name, "MPC") != NULL;
	if (snd_seq_connect_from(seq, myPort, client, port) == 0)
		fprintf(stderr, "MPC: MIDI in from %d:%d %s / %s%s\n", client, port, name, snd_seq_port_info_get_name(pi),
				client < 256 && mpcClient[client] ? " (MPC controls)" : "");
}

static void connectAll()
{
	snd_seq_client_info_t* ci;
	snd_seq_port_info_t* pi;
	snd_seq_client_info_alloca(&ci);
	snd_seq_port_info_alloca(&pi);
	snd_seq_client_info_set_client(ci, -1);
	while (snd_seq_query_next_client(seq, ci) >= 0)
	{
		int client = snd_seq_client_info_get_client(ci);
		snd_seq_port_info_set_client(pi, client);
		snd_seq_port_info_set_port(pi, -1);
		while (snd_seq_query_next_port(seq, pi) >= 0)
			connectPort(client, snd_seq_port_info_get_port(pi));
	}
}

static void releasePads()
{
	for (int i = 0; i < 16; i++)
		if (padNote[i] >= 0)
		{
			pushNote(padNote[i], 0, false);
			padNote[i] = -1;
		}
}

static void mpcButton(int note, bool on)
{
	bool shift = shiftHeld;
	if (note == 0x31)	// SHIFT
	{
		shiftHeld = on;
		return;
	}
	if (!on)
		return;
	switch (note)
	{
		case 0x52: tapKey(SDLK_RETURN); break;								// PLAY: play song
		case 0x53: tapKey(SDLK_RETURN, KMOD_LCTRL); break;					// PLAY START: play pattern
		case 0x51: tapKey(SDLK_ESCAPE); break;								// STOP (hold 1 s = exit)
		case 0x49: tapKey(SDLK_SPACE); break;								// REC: edit mode on/off
		case 0x43: tapKey(shift ? SDLK_y : SDLK_z, KMOD_LCTRL); break;		// UNDO (SHIFT: redo)
		case 0x44: tapKey(SDLK_LEFT); break;								// <
		case 0x45: tapKey(SDLK_RIGHT); break;								// >
		case 0x47: tapKey(SDLK_TAB, KMOD_LSHIFT); break;					// <<: previous channel
		case 0x48: tapKey(SDLK_TAB); break;									// >>: next channel
		case 0x38: tapKey(SDLK_UP); break;
		case 0x39: tapKey(SDLK_DOWN); break;
		case 0x42: tapKey(SDLK_RIGHT); break;
		case 0x29: tapKey(SDLK_o, KMOD_LCTRL); break;						// LOAD/BROWSE: load song
		case 0x32: tapKey(SDLK_s, shift ? (KMOD_LCTRL | KMOD_LSHIFT) : KMOD_LCTRL); break;	// SAVE (SHIFT: save as)
		case 0x72: case 0x7F: pushInternal(ACTION_TOGGLE_KEYBOARD); break;	// NOTES: on-screen keyboard
		case 0x36:															// + : pads up an octave
		case 0x37:															// - : pads down an octave
			releasePads();
			padBase = SDL_clamp(padBase + (note == 0x36 ? 12 : -12), 12, 108);
			fprintf(stderr, "MPC: pad 1 = MIDI note %d\n", padBase);
			break;
		default:
			if (logged < 40)
			{
				fprintf(stderr, "MPC: button note 0x%02x (unassigned)\n", note);
				logged++;
			}
			break;
	}
}

static void handleSeqEvent(const snd_seq_event_t* ev)
{
	int client = ev->source.client;
	bool fromMpc = client >= 0 && client < 256 && mpcClient[client];

	switch (ev->type)
	{
		case SND_SEQ_EVENT_PORT_START:
			connectPort(ev->data.addr.client, ev->data.addr.port);
			return;

		case SND_SEQ_EVENT_NOTEON:
		case SND_SEQ_EVENT_NOTEOFF:
		{
			int note = ev->data.note.note, ch = ev->data.note.channel;
			int vel = ev->data.note.velocity;
			bool on = ev->type == SND_SEQ_EVENT_NOTEON && vel > 0;
			if (fromMpc)
			{
				if (ch == 0)
					mpcButton(note, on);
				else if (ch == 9)
				{
					int pad = padIndex(note);
					if (pad < 0)
						return;
					if (on)
					{
						if (padNote[pad] >= 0)
							pushNote(padNote[pad], 0, false);
						padNote[pad] = SDL_clamp(padBase + pad, 0, 127);
						pushNote(padNote[pad], 0xFF, true);
					}
					else if (padNote[pad] >= 0)
					{
						pushNote(padNote[pad], 0, false);
						padNote[pad] = -1;
					}
				}
				return;
			}
			// any other MIDI keyboard: notes on all channels
			pushNote(note, 0xFF, on);
			return;
		}

		case SND_SEQ_EVENT_CONTROLLER:
		{
			if (!fromMpc || ev->data.control.channel != 0)
				return;
			int v = ev->data.control.value & 0x7F;
			int delta = v <= 0x40 ? v : v - 0x80;
			if (ev->data.control.param == 0x64 && delta)	// data wheel: rows (SHIFT: pages)
			{
				SDL_Keycode k = delta > 0 ? (shiftHeld ? SDLK_PAGEDOWN : SDLK_DOWN) : (shiftHeld ? SDLK_PAGEUP : SDLK_UP);
				int n = SDL_min(abs(delta), 8);
				for (int i = 0; i < n; i++)
					tapKey(k);
			}
			return;
		}

		default:
			return;
	}
}

static void* midiThreadMain(void*)
{
	int npfd = snd_seq_poll_descriptors_count(seq, POLLIN);
	struct pollfd* pfd = (struct pollfd*)calloc(npfd, sizeof(struct pollfd));
	snd_seq_poll_descriptors(seq, pfd, npfd, POLLIN);
	while (midiRunning)
	{
		if (poll(pfd, npfd, 200) <= 0)
			continue;
		snd_seq_event_t* ev = NULL;
		while (snd_seq_event_input(seq, &ev) >= 0 && ev)
			handleSeqEvent(ev);
	}
	free(pfd);
	return NULL;
}

void startMidi()
{
	pushTestKeys();
	for (int i = 0; i < 16; i++)
		padNote[i] = -1;
	padBase = SDL_clamp(envInt("MPC_PAD_BASE", 60), 12, 108);
	if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0)
	{
		fprintf(stderr, "MPC: cannot open ALSA sequencer: no pads or buttons\n");
		seq = NULL;
		return;
	}
	snd_seq_set_client_name(seq, "MilkyTracker");
	myPort = snd_seq_create_simple_port(seq, "MIDI in", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
										SND_SEQ_PORT_TYPE_APPLICATION | SND_SEQ_PORT_TYPE_MIDI_GENERIC);
	// new MIDI gear (USB keyboards plugged in later) is announced on the system port
	snd_seq_connect_from(seq, myPort, SND_SEQ_CLIENT_SYSTEM, SND_SEQ_PORT_SYSTEM_ANNOUNCE);
	connectAll();
	fprintf(stderr, "MPC: pads start at MIDI note %d\n", padBase);
	midiRunning = true;
	if (pthread_create(&midiThread, NULL, midiThreadMain, NULL) != 0)
	{
		midiRunning = false;
		fprintf(stderr, "MPC: cannot start MIDI thread\n");
	}
}

void shutdown()
{
	if (midiRunning)
	{
		midiRunning = false;
		pthread_join(midiThread, NULL);
	}
	if (seq)
	{
		snd_seq_close(seq);
		seq = NULL;
	}
}

#else // no ALSA (desktop test builds)

void startMidi()
{
	pushTestKeys();
	fprintf(stderr, "MPC: built without ALSA: no pads or buttons\n");
	(void)pushNote;
	(void)tapKey;
}

void shutdown()
{
}

#endif // MPC_HAVE_ALSA

} // namespace mpc

#endif // MPC
