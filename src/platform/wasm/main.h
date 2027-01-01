/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "platform/sdl/sdl-audio.h"
#include "platform/sdl/sdl-events.h"

#include "platform/opengl/gles2.h"

#include <mgba/core/input.h>

#ifdef DISABLE_THREADING
#include <mgba/core/rewind.h>
#else
#include <mgba/core/thread.h>
#endif

typedef struct {
	double lastTime;
	double fps;
	int frames;
} FPSCounter;

typedef struct {
	double lastTime;
	int intervalSeconds;
} AutoSaveStateTimer;

// represents global items used in rendering mGBA in the wasm platform
struct mEmscriptenRenderer {
	struct mCore* core;
	mColor* outputBuffer;

	SDL_Window* window;
	SDL_GLContext* glCtx;
	struct mGLES2Context gl2;
	struct VideoShader customShader;
	FPSCounter fpsCounter;
	AutoSaveStateTimer autoSaveStateTimer;

	struct mSDLAudio audio;
	struct {
		SDL_GameController* pad;
		// Current bindings, retained across games.
		struct mInputMap bindingMap;
		// Default bindings, used by the getters and reset methods.
		struct mInputMap defaultBindingMap;
		// Input state collected on the browser thread.
		uint32_t keyboardKeys, directKeys, padKeys;
		// Combined input snapshot consumed by the emulation thread.
		uint32_t coreKeys;
		bool padAvailable, padNeedsNeutral;
	} input;
#ifdef DISABLE_THREADING
	struct mCoreRewindContext rewind;
	bool rewinding;
	double lastTick;
	double pendingFrames;
#else
	struct mCoreThread* thread;
#endif

	// persistent options for the core at runtime, limited
	// subset of mCoreOptions and custom functionality
	double fastForwardMultiplier;
	int volume;
	int frameSkip;
	int baseFpsTarget;
	int rewindBufferCapacity;
	int rewindBufferInterval;
	int highResolutionScale;
	bool videoSync;
	bool audioSync;
	bool timestepSync;
	bool threadedVideo;
	bool rewindEnable;
	bool gamepadInputEnabled;
	bool showFpsCounter;
	bool restoreAutoSaveStateOnLoad;
	bool autoSaveStateEnable;
};