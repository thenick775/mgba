/* Copyright (c) 2013-2019 Jeffrey Pfau
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "main.h"

#include <mgba-util/vfs.h>
#include <mgba/core/core.h>
#include <mgba/core/serialize.h>
#include <mgba/core/version.h>
#include <mgba/gba/interface.h>
#include <mgba/internal/gba/input.h>
#ifndef DISABLE_THREADING
#include <emscripten/threading.h>
#include <mgba/core/lockstep.h>
#include <mgba/internal/gba/sio.h>
#include <mgba/internal/gba/sio/lockstep.h>
#endif

#include "draw-fps.h"
#include "platform/sdl/sdl-audio.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_keyboard.h>
#include <emscripten.h>

#define PORT "wasm"

// global renderer
static struct mEmscriptenRenderer* renderer = NULL;

enum AutoSaveStateMode {
	AUTO_SAVE_STATE_LOAD,
	AUTO_SAVE_STATE_SAVE,
};

#ifndef DISABLE_THREADING
typedef struct {
	struct mLockstepThreadUser d;
	int requestedId;
} mEmscriptenLinkUser;

typedef struct {
	int playerCount;
	int activePlayer;
	bool running;

	struct mCore* cores[MAX_GBAS];
	struct mCoreThread* threads[MAX_GBAS];
	uint32_t inputKeys[MAX_GBAS];
	mColor* outputBuffers[MAX_GBAS];
	struct GBASIOLockstepCoordinator coordinator;
	struct GBASIOLockstepDriver sioDrivers[MAX_GBAS];
	mEmscriptenLinkUser users[MAX_GBAS];
} mEmscriptenLinkSession;

static mEmscriptenLinkSession* linkSession = NULL;
#endif

static unsigned gOutputBufW = 0;
static unsigned gOutputBufH = 0;

// log utilities
static void _log(struct mLogger*, int category, enum mLogLevel level, const char* format, va_list args);
static struct mLogFilter logFilter;
static struct mLogger logCtx = {
	.log = _log,
	.filter = &logFilter,
};
static void (*logCallback)(int, const char*, const char*) = NULL;

static void destroyGLES2Display(void) {
	if (!renderer->glCtx) {
		return;
	}

	if (renderer->customShader.passes) {
		mGLES2ShaderDetach(&renderer->gl2);
		mGLES2ShaderFree(&renderer->customShader);
	}
	renderer->gl2.d.deinit(&renderer->gl2.d);
	SDL_GL_DeleteContext(renderer->glCtx);
	renderer->glCtx = NULL;
	if (renderer->window) {
		SDL_DestroyWindow(renderer->window);
		renderer->window = NULL;
	}
	free(renderer->outputBuffer);
	renderer->outputBuffer = NULL;
	gOutputBufW = 0;
	gOutputBufH = 0;
}

#ifndef DISABLE_THREADING
static int linkRequestedId(struct mLockstepUser* user) {
	mEmscriptenLinkUser* linkUser = (mEmscriptenLinkUser*) user;
	return linkUser->requestedId;
}

static bool linkPlayerIndexValid(int player) {
	return linkSession && player >= 1 && player <= linkSession->playerCount;
}

static struct mCore* activeInputCore(void) {
	if (linkPlayerIndexValid(linkSession ? linkSession->activePlayer : 0)) {
		return linkSession->cores[linkSession->activePlayer - 1];
	}
	return renderer ? renderer->core : NULL;
}

static void setLinkAudioPlayer(int player) {
	if (!linkPlayerIndexValid(player) || !linkSession->threads[player - 1]) {
		return;
	}

	renderer->audio.core = linkSession->cores[player - 1];
	renderer->audio.sync = &linkSession->threads[player - 1]->impl->sync;
}

static void destroyLinkSession(void) {
	if (!linkSession) {
		return;
	}

	linkSession->running = false;
	destroyGLES2Display();

	if (renderer->audio.core) {
		mSDLPauseAudio(&renderer->audio);
		mSDLDeinitAudio(&renderer->audio);
		renderer->audio.core = NULL;
		renderer->audio.sync = NULL;
	}

	for (int i = 0; i < linkSession->playerCount; ++i) {
		if (linkSession->threads[i]) {
			mCoreThreadEnd(linkSession->threads[i]);
			mCoreThreadJoin(linkSession->threads[i]);
			free(linkSession->threads[i]);
			linkSession->threads[i] = NULL;
		}
		if (linkSession->cores[i]) {
			linkSession->cores[i]->unloadROM(linkSession->cores[i]);
			mCoreConfigDeinit(&linkSession->cores[i]->config);
			mInputMapDeinit(&linkSession->cores[i]->inputMap);
			linkSession->cores[i]->deinit(linkSession->cores[i]);
			linkSession->cores[i] = NULL;
		}
		free(linkSession->outputBuffers[i]);
		linkSession->outputBuffers[i] = NULL;
	}

	GBASIOLockstepCoordinatorDeinit(&linkSession->coordinator);
	free(linkSession);
	linkSession = NULL;
	renderer->core = NULL;
}

static void wrapped_log(int level, const char* categoryName, const char* message) {
	MAIN_THREAD_EM_ASM(
	    {
		    const funcPtr = $0;
		    const func = wasmTable.get(funcPtr);
		    if (func)
			    func($1, $2, $3);
	    },
	    (int) logCallback, level, categoryName, message);
}
#else
static struct mCore* activeInputCore(void) {
	return renderer ? renderer->core : NULL;
}
#endif

static bool beginCoreAccess(void) {
	if (!renderer->core) {
		return false;
	}
#ifndef DISABLE_THREADING
	if (!renderer->thread) {
		return false;
	}
	mCoreThreadInterrupt(renderer->thread);
#endif
	return true;
}

static void endCoreAccess(void) {
#ifndef DISABLE_THREADING
	if (renderer->thread) {
		mCoreThreadContinue(renderer->thread);
	}
#endif
}

// stored core callback function pointers
typedef struct {
	void (*alarm)(void*);
	void (*coreCrashed)(void*);
	void (*keysRead)(void*);
	void (*savedataUpdated)(void*);
	void (*videoFrameEnded)(void*);
	void (*videoFrameStarted)(void*);
	void (*autoSaveStateCaptured)(void*);
	void (*autoSaveStateLoaded)(void*);
	void (*gamepadConnected)(void*);
	void (*gamepadDisconnected)(void*);
} CallbackStorage;

static CallbackStorage callbackStorage;

// Macro to create wrapper functions, necessary as some core callbacks want to access
// things like the file system on the CPU thread, which can only be done on the main thread.
#ifndef DISABLE_THREADING
#define DEFINE_WRAPPER(field)                            \
	static void wrapped_##field(void* context) {         \
		MAIN_THREAD_EM_ASM(                              \
		    {                                            \
			    const funcPtr = $0;                      \
			    const ctx = $1;                          \
			    const func = wasmTable.get(funcPtr);     \
			    if (func)                                \
				    func(ctx);                           \
		    },                                           \
		    (int) callbackStorage.field, (int) context); \
	}

// Generate wrapper functions
DEFINE_WRAPPER(alarm)
DEFINE_WRAPPER(coreCrashed)
DEFINE_WRAPPER(keysRead)
DEFINE_WRAPPER(savedataUpdated)
DEFINE_WRAPPER(videoFrameEnded)
DEFINE_WRAPPER(videoFrameStarted)
#endif

/**
 * Exposed core contract methods
 */

EMSCRIPTEN_KEEPALIVE bool screenshot(char* fileName) {
	bool success = false;
	int mode = O_CREAT | O_TRUNC | O_WRONLY;
	struct VFile* vf;
	struct mCore* core = activeInputCore();

	if (!core)
		return false;

	struct VDir* dir = core->dirs.screenshot;

	if (strlen(fileName)) {
		vf = dir->openFile(dir, fileName, mode);
	} else {
		vf = VDirFindNextAvailable(dir, core->dirs.baseName, "-", ".png", mode);
	}

	if (!vf)
		return false;

	success = mCoreTakeScreenshotVF(core, vf);
	vf->close(vf);

	return success;
}

static uint32_t keyBit(int id) {
	return id >= 0 && id < GBA_KEY_MAX ? 1U << id : 0;
}

static void applyCoreKeys(struct mCore* core, uint32_t keys) {
	if (core->getKeys(core) != keys) {
		core->setKeys(core, keys);
	}
}

#ifndef DISABLE_THREADING
static void applyThreadInput(struct mCoreThread* thread) {
	uint32_t keys;
	ATOMIC_LOAD(keys, *(uint32_t*) thread->userData);
	applyCoreKeys(thread->core, keys);
}
#endif

static void applyInput(void) {
	struct mCore* core = activeInputCore();
	if (!core) {
		return;
	}
	uint32_t keys = renderer->input.keyboardKeys | renderer->input.directKeys | renderer->input.padKeys;
#ifndef DISABLE_THREADING
	// A synchronous JS callback can arrive while the CPU is waiting on the browser.
	// Never interrupt it or take its frame/audio locks from the input path.
	uint32_t* target = linkSession ? &linkSession->inputKeys[linkSession->activePlayer - 1] : &renderer->input.coreKeys;
	ATOMIC_STORE(*target, keys);
#else
	applyCoreKeys(core, keys);
#endif
}

EMSCRIPTEN_KEEPALIVE void buttonPress(int id) {
	if (activeInputCore()) {
		renderer->input.directKeys |= keyBit(id);
		applyInput();
	}
}

EMSCRIPTEN_KEEPALIVE void buttonUnpress(int id) {
	renderer->input.directKeys &= ~keyBit(id);
	applyInput();
}

static void resetGamepadInput(void) {
	renderer->input.padNeedsNeutral = true;
	renderer->input.padKeys = 0;
	applyInput();
}

static void copyBindingType(struct mInputMap* target, const struct mInputMap* source, uint32_t type) {
	mInputUnbindAllKeys(target, type);
	for (int i = 0; i < GBA_KEY_MAX; ++i) {
		int key = mInputQueryBinding(source, type, i);
		if (key >= 0) {
			mInputBindKey(target, type, key, i);
		}
	}
	if (type != SDL_BINDING_CONTROLLER) {
		return;
	}
	mInputUnbindAllAxes(target, type);
	mInputUnbindAllHats(target, type);
	for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX; ++i) {
		const struct mInputAxis* axis = mInputQueryAxis(source, type, i);
		if (axis) {
			mInputBindAxis(target, type, i, axis);
		}
	}
}

static void copyBindings(struct mInputMap* target) {
	copyBindingType(target, &renderer->input.bindingMap, SDL_BINDING_KEY);
	copyBindingType(target, &renderer->input.bindingMap, SDL_BINDING_CONTROLLER);
}

static void syncBindings(bool keyboard) {
#ifndef DISABLE_THREADING
	if (linkSession) {
		for (int i = 0; i < linkSession->playerCount; ++i) {
			if (linkSession->cores[i]) {
				copyBindings(&linkSession->cores[i]->inputMap);
			}
		}
	} else
#endif
	    if (renderer && renderer->core) {
		copyBindings(&renderer->core->inputMap);
	}
	if (renderer) {
		if (keyboard) {
			renderer->input.keyboardKeys = 0;
			SDL_FlushEvents(SDL_KEYDOWN, SDL_KEYUP);
			applyInput();
		} else {
			resetGamepadInput();
		}
	}
}

EMSCRIPTEN_KEEPALIVE bool bindKey(const char* bindingName, int inputCode) {
	int key = SDL_GetKeyFromName(bindingName);
	if (key == SDLK_UNKNOWN || key == SDLK_f || key == SDLK_r || key == SDLK_LSHIFT || key == SDLK_RSHIFT ||
	    key == SDLK_LCTRL || key == SDLK_RCTRL || key == SDLK_LALT || key == SDLK_RALT || key == SDLK_LGUI ||
	    key == SDLK_RGUI) {
		return false;
	}

	mInputBindKey(&renderer->input.bindingMap, SDL_BINDING_KEY, key, inputCode);
	syncBindings(true);
	return true;
}

EMSCRIPTEN_KEEPALIVE const char* getKeyName(int key) {
	return SDL_GetKeyName(key);
}

EMSCRIPTEN_KEEPALIVE int getGamepadInputFromName(int axis, const char* name) {
	int index =
	    axis ? (int) SDL_GameControllerGetAxisFromString(name) : (int) SDL_GameControllerGetButtonFromString(name);
	const char* canonical =
	    axis ? SDL_GameControllerGetStringForAxis(index) : SDL_GameControllerGetStringForButton(index);
	return canonical && !strcmp(name, canonical) ? index : -1;
}

EMSCRIPTEN_KEEPALIVE const char* getGamepadInputName(int axis, int index) {
	return axis ? SDL_GameControllerGetStringForAxis(index) : SDL_GameControllerGetStringForButton(index);
}

EMSCRIPTEN_KEEPALIVE const char* getGamepadInputDisplayName(int axis, int index) {
	if (index < 0 || index >= (axis ? SDL_CONTROLLER_AXIS_MAX : SDL_CONTROLLER_BUTTON_MAX)) {
		return NULL;
	}
	SDL_GameController* pad = renderer ? renderer->input.pad : NULL;
	if (pad && !SDL_GameControllerGetAttached(pad)) {
		pad = NULL;
	}
	const char* name = axis ? mSDLAxisName(pad, index) : mSDLButtonName(pad, index);
	if (!name || !*name) {
		name = axis ? SDL_GameControllerGetStringForAxis(index) : SDL_GameControllerGetStringForButton(index);
	}
	return name;
}

EMSCRIPTEN_KEEPALIVE int getDefaultInputBinding(int input, int controller) {
	return mInputQueryBinding(&renderer->input.defaultBindingMap, controller ? SDL_BINDING_CONTROLLER : SDL_BINDING_KEY,
	                          input);
}

EMSCRIPTEN_KEEPALIVE int getDefaultGamepadAxis(int input, int direction) {
	for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX; ++i) {
		const struct mInputAxis* axis = mInputQueryAxis(&renderer->input.defaultBindingMap, SDL_BINDING_CONTROLLER, i);
		if (axis && (direction ? axis->highDirection : axis->lowDirection) == input) {
			return i;
		}
	}
	return -1;
}

EMSCRIPTEN_KEEPALIVE void bindInput(int input, int key, int controller) {
	mInputBindKey(&renderer->input.bindingMap, controller ? SDL_BINDING_CONTROLLER : SDL_BINDING_KEY, key, input);
	syncBindings(!controller);
}

EMSCRIPTEN_KEEPALIVE void bindGamepadAxis(int input, int axis, int direction) {
	const struct mInputAxis* existing = mInputQueryAxis(&renderer->input.bindingMap, SDL_BINDING_CONTROLLER, axis);
	struct mInputAxis desc = existing ? *existing : (struct mInputAxis) { -1, -1, 0x4000, -0x4000 };
	if (desc.lowDirection == input) {
		desc.lowDirection = -1;
	}
	if (desc.highDirection == input) {
		desc.highDirection = -1;
	}
	if (direction) {
		desc.highDirection = input;
	} else {
		desc.lowDirection = input;
	}
	mInputBindAxis(&renderer->input.bindingMap, SDL_BINDING_CONTROLLER, axis, &desc);
	syncBindings(false);
}

EMSCRIPTEN_KEEPALIVE void resetInputBindings(int controller) {
	copyBindingType(&renderer->input.bindingMap, &renderer->input.defaultBindingMap,
	                controller ? SDL_BINDING_CONTROLLER : SDL_BINDING_KEY);
	syncBindings(!controller);
}

EMSCRIPTEN_KEEPALIVE const char* getGamepadName(void) {
	if (!renderer || !renderer->input.pad) {
		return renderer && renderer->input.padAvailable ? "" : NULL;
	}
	const char* name = SDL_GameControllerName(renderer->input.pad);
	return name && name[0] ? name : "Game controller";
}

static void updateGamepad(void) {
	SDL_GameController* previous = renderer->input.pad;
	if (!renderer->input.padAvailable || (previous && SDL_GameControllerGetAttached(previous))) {
		return;
	}
	renderer->input.pad = NULL;
	if (previous) {
		resetGamepadInput();
		SDL_GameControllerClose(previous);
		if (callbackStorage.gamepadDisconnected) {
			callbackStorage.gamepadDisconnected(NULL);
		}
	}
	int count = SDL_NumJoysticks();
	for (int i = 0; i < count; ++i) {
		if (SDL_IsGameController(i) && (renderer->input.pad = SDL_GameControllerOpen(i))) {
			break;
		}
	}
	if (renderer->input.pad && callbackStorage.gamepadConnected) {
		callbackStorage.gamepadConnected(NULL);
	}
}

static void pollGamepad(void) {
	struct mCore* core = activeInputCore();
	SDL_GameController* pad = renderer->input.pad;
	if (!pad || !renderer->gamepadInputEnabled || !core) {
		return;
	}
	const struct mInputMap* map = &core->inputMap;
	uint32_t keys = 0;
	for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX; ++i) {
		keys |= keyBit(mInputMapAxis(map, SDL_BINDING_CONTROLLER, i, SDL_GameControllerGetAxis(pad, i)));
	}
	for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX; ++i) {
		if (SDL_GameControllerGetButton(pad, i)) {
			keys |= keyBit(mInputMapKey(map, SDL_BINDING_CONTROLLER, i));
		}
	}
	if (renderer->input.padNeedsNeutral) {
		renderer->input.padNeedsNeutral = keys != 0;
		return;
	}
	if (keys != renderer->input.padKeys) {
		renderer->input.padKeys = keys;
		applyInput();
	}
}

EMSCRIPTEN_KEEPALIVE void toggleRewind(bool toggle) {
#ifdef DISABLE_THREADING
	renderer->rewinding = toggle && renderer->rewindEnable;
#else
	if (renderer->thread)
		mCoreThreadSetRewinding(renderer->thread, toggle);
#endif
}

EMSCRIPTEN_KEEPALIVE void setVolume(float vol) {
	if (vol > 2.0 || vol < 0)
		return; // this is a percentage so more than 200% is insane.

	int volume = (int) (vol * 0x100);
	renderer->volume = volume;
#ifndef DISABLE_THREADING
	if (linkSession && linkSession->running) {
		for (int i = 0; i < linkSession->playerCount; ++i) {
			struct mCore* core = linkSession->cores[i];
			if (!core) {
				continue;
			}
			mCoreConfigSetDefaultIntValue(&core->config, "volume", volume);
			core->reloadConfigOption(core, "volume", &core->config);
		}
		return;
	}
#endif

	if (renderer->core) {
		mCoreConfigSetDefaultIntValue(&renderer->core->config, "volume", volume);
		renderer->core->reloadConfigOption(renderer->core, "volume", &renderer->core->config);
	}
}

EMSCRIPTEN_KEEPALIVE float getVolume() {
	struct mCore* core = activeInputCore();
	return core ? (float) core->opts.volume / 0x100 : 0.0;
}

EMSCRIPTEN_KEEPALIVE int getMainLoopTimingMode() {
	int mode = -1;
	int value = -1;
	emscripten_get_main_loop_timing(&mode, &value);
	return mode;
}

EMSCRIPTEN_KEEPALIVE int getMainLoopTimingValue() {
	int mode = -1;
	int value = -1;
	emscripten_get_main_loop_timing(&mode, &value);
	return value;
}

EMSCRIPTEN_KEEPALIVE void setMainLoopTiming(int mode, int value) {
	emscripten_set_main_loop_timing(mode, value);
}

// full handling of fast forward, interrupts and thread logic included
void updateFastForward(double multiplier) {
#ifndef DISABLE_THREADING
	if (linkSession && linkSession->running) {
		for (int i = 0; i < linkSession->playerCount; ++i) {
			struct mCore* core = linkSession->cores[i];
			struct mCoreThread* thread = linkSession->threads[i];
			if (!core || !thread || multiplier == 0) {
				continue;
			}
			thread->impl->sync.fpsTarget = (double) renderer->baseFpsTarget * multiplier;
			mCoreConfigSetDefaultFloatValue(&core->config, "fpsTarget", (double) renderer->baseFpsTarget * multiplier);
			core->reloadConfigOption(core, "fpsTarget", &core->config);
		}
		return;
	}

	if (renderer->thread && renderer->videoSync) {
		mCoreThreadInterrupt(renderer->thread);
		renderer->thread->impl->sync.videoFrameWait = (multiplier > 1) ? false : renderer->videoSync;
		renderer->thread->impl->sync.audioWait = (multiplier > 1) ? true : renderer->audioSync;
		mCoreThreadContinue(renderer->thread);
	}

	if (!renderer->core || !renderer->thread || multiplier == 0) {
		return;
	}
	renderer->thread->impl->sync.fpsTarget = renderer->baseFpsTarget * multiplier;
#else
	if (!renderer->core || multiplier == 0) {
		return;
	}
	renderer->core->opts.fpsTarget = renderer->baseFpsTarget * multiplier;
#endif
	mCoreConfigSetDefaultFloatValue(&renderer->core->config, "fpsTarget",
	                                (double) renderer->baseFpsTarget * multiplier);
	renderer->core->reloadConfigOption(renderer->core, "fpsTarget", &renderer->core->config);

	if (renderer->frameSkip == 0) {
		// fast forward starts at 1, frameskip starts at 0
		mCoreConfigSetDefaultIntValue(&renderer->core->config, "frameskip", multiplier - 1);
		renderer->core->reloadConfigOption(renderer->core, "frameskip", &renderer->core->config);
	}
}

EMSCRIPTEN_KEEPALIVE void setFastForwardMultiplier(int multiplier) {
	if (multiplier > 0) {
		renderer->fastForwardMultiplier = multiplier;
	} else if (multiplier < 0) {
		renderer->fastForwardMultiplier = -1.0 / (double) multiplier;
	}

	updateFastForward(renderer->fastForwardMultiplier);
}

EMSCRIPTEN_KEEPALIVE int getFastForwardMultiplier() {
	double m = renderer->fastForwardMultiplier;
	// reverse the translation used in setFastForwardMultiplier
	return (m < 1.0) ? (int) (-1.0 / m) : (int) m;
}

EMSCRIPTEN_KEEPALIVE void quitGame() {
#ifndef DISABLE_THREADING
	destroyLinkSession();
#endif

	if (renderer->core) {
		emscripten_pause_main_loop();
		if (renderer->audio.core) {
			mSDLPauseAudio(&renderer->audio);
			mSDLDeinitAudio(&renderer->audio);
		}
#ifdef DISABLE_THREADING
		mCoreRewindContextDeinit(&renderer->rewind);
		renderer->rewinding = false;
		renderer->lastTick = 0;
#else
		if (renderer->thread) {
			mCoreThreadEnd(renderer->thread);
			mCoreThreadJoin(renderer->thread);
			free(renderer->thread);
			renderer->thread = NULL;
		}
#endif

		renderer->core->unloadROM(renderer->core);
		mCoreConfigDeinit(&renderer->core->config);
		mInputMapDeinit(&renderer->core->inputMap);
		renderer->core->deinit(renderer->core);
		renderer->core = NULL;
		renderer->audio.core = NULL;

		renderer->autoSaveStateTimer.lastTime = 0;

		destroyGLES2Display();
	}
}

EMSCRIPTEN_KEEPALIVE void quitMgba() {
	emscripten_cancel_main_loop();
	quitGame();
	mInputMapDeinit(&renderer->input.bindingMap);
	mInputMapDeinit(&renderer->input.defaultBindingMap);
	if (renderer->input.padAvailable) {
		if (renderer->input.pad) {
			SDL_GameControllerClose(renderer->input.pad);
			renderer->input.pad = NULL;
		}
		SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
		renderer->input.padAvailable = false;
	}
	exit(0);
}

static struct VFile* openAutoSaveStateFile(enum AutoSaveStateMode mode) {
	struct VDir* dir = VDirOpen("/autosave");
	if (!dir) {
		return NULL;
	}
	char name[PATH_MAX + 14];
	snprintf(name, sizeof(name), "%s_auto.ss", renderer->core->dirs.baseName);
	int flags = mode == AUTO_SAVE_STATE_SAVE ? O_CREAT | O_TRUNC | O_RDWR : O_RDONLY;
	struct VFile* vf = dir->openFile(dir, name, flags);
	dir->close(dir);
	return vf;
}

static bool accessAutoSaveState(enum AutoSaveStateMode mode) {
	struct VFile* vf = openAutoSaveStateFile(mode);
	if (!vf || !beginCoreAccess()) {
		if (vf) {
			vf->close(vf);
		}
		return false;
	}
	bool result = mode == AUTO_SAVE_STATE_SAVE ? mCoreSaveStateNamed(renderer->core, vf, SAVESTATE_ALL) :
	                                             mCoreLoadStateNamed(renderer->core, vf, SAVESTATE_ALL);
	endCoreAccess();
	return vf->close(vf) && result;
}

EMSCRIPTEN_KEEPALIVE bool autoSaveState() {
	return accessAutoSaveState(AUTO_SAVE_STATE_SAVE);
}

EMSCRIPTEN_KEEPALIVE bool loadAutoSaveState() {
	return accessAutoSaveState(AUTO_SAVE_STATE_LOAD);
}

EMSCRIPTEN_KEEPALIVE void quickReload() {
	struct VFile* vf =
	    renderer->core && renderer->restoreAutoSaveStateOnLoad ? openAutoSaveStateFile(AUTO_SAVE_STATE_LOAD) : NULL;
	if (beginCoreAccess()) {
#ifdef DISABLE_THREADING
		mCoreRewindContextDeinit(&renderer->rewind);
		renderer->rewinding = false;
		renderer->lastTick = 0;
#endif
		renderer->core->reset(renderer->core);
		bool loaded = vf && mCoreLoadStateNamed(renderer->core, vf, SAVESTATE_ALL);
		if (loaded && callbackStorage.autoSaveStateLoaded) {
			callbackStorage.autoSaveStateLoaded(NULL);
		}
		endCoreAccess();
	}
	if (vf) {
		vf->close(vf);
	}
}

EMSCRIPTEN_KEEPALIVE void pauseGame() {
	mSDLPauseAudio(&renderer->audio);

#ifdef DISABLE_THREADING
	renderer->lastTick = 0;
	renderer->pendingFrames = 0;
#else
	if (renderer->thread)
		mCoreThreadPause(renderer->thread);
#endif

	renderer->autoSaveStateTimer.lastTime = 0;

	emscripten_pause_main_loop();
}

EMSCRIPTEN_KEEPALIVE void resumeGame() {
	mSDLResumeAudio(&renderer->audio);

#ifndef DISABLE_THREADING
	if (renderer->thread)
		mCoreThreadUnpause(renderer->thread);
#endif
	updateGamepad();
	emscripten_resume_main_loop();
}

EMSCRIPTEN_KEEPALIVE void pauseAudio() {
	mSDLPauseAudio(&renderer->audio);
}

EMSCRIPTEN_KEEPALIVE void resumeAudio() {
	mSDLResumeAudio(&renderer->audio);
}

EMSCRIPTEN_KEEPALIVE void setEventEnable(bool toggle) {
	if (!toggle) {
		renderer->input.keyboardKeys = 0;
		applyInput();
	}
	int state = toggle ? SDL_ENABLE : SDL_DISABLE;
	SDL_EventState(SDL_TEXTINPUT, state);
	SDL_EventState(SDL_KEYDOWN, state);
	SDL_EventState(SDL_KEYUP, state);
	SDL_EventState(SDL_MOUSEMOTION, state);
	SDL_EventState(SDL_MOUSEBUTTONDOWN, state);
	SDL_EventState(SDL_MOUSEBUTTONUP, state);
}

EMSCRIPTEN_KEEPALIVE bool saveState(int slot) {
	bool result = false;
	if (beginCoreAccess()) {
		result = mCoreSaveState(renderer->core, slot, SAVESTATE_ALL);
		endCoreAccess();
		return result;
	}
	return false;
}

EMSCRIPTEN_KEEPALIVE bool loadState(int slot) {
	bool result = false;
	if (beginCoreAccess()) {
		result = mCoreLoadState(renderer->core, slot, SAVESTATE_ALL);
		endCoreAccess();
		return result;
	}
	return false;
}

// loads all cheats files located in the cores cheatsPath,
// cheat files must match the name of the rom they are
// to be applied to, and must end with the extension .cheats
// supported cheat formats:
//  - mGBA custom format
//  - libretro format
//  - EZFCht format
EMSCRIPTEN_KEEPALIVE bool autoLoadCheats() {
	if (beginCoreAccess()) {
		bool result = false;
		result = mCoreAutoloadCheats(renderer->core);
		endCoreAccess();
		return result;
	}
	return false;
}

void mGLCommonSwap(struct VideoBackend* context) {
	struct mEmscriptenRenderer* renderer = (struct mEmscriptenRenderer*) context->user;
	SDL_GL_SwapWindow(renderer->window);
}

bool mGLES2Init(struct mEmscriptenRenderer* renderer, int width, int height) {
	SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);

	// Create SDL2 window
	renderer->window =
	    SDL_CreateWindow(NULL, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, width, height, SDL_WINDOW_OPENGL);
	if (!renderer->window) {
		EM_ASM({ console.error('SDL_CreateWindow failed') });
		return false;
	}

	// Create OpenGL context
	renderer->glCtx = SDL_GL_CreateContext(renderer->window);
	if (!renderer->glCtx) {
		SDL_DestroyWindow(renderer->window);
		renderer->window = NULL;
		return false;
	}
	SDL_GL_MakeCurrent(renderer->window, renderer->glCtx);
	SDL_GL_SetSwapInterval(1); // VSync

	SDL_SetWindowMinimumSize(renderer->window, width, height);

	// Allocate aligned output buffer
	size_t size = width * height * BYTES_PER_PIXEL;
	posix_memalign((void**) &renderer->outputBuffer, 16, size);
	memset(renderer->outputBuffer, 0, size);

	gOutputBufW = (unsigned) width;
	gOutputBufH = (unsigned) height;

	// Initialize GLES2 context
	mGLES2ContextCreate(&renderer->gl2);

	renderer->gl2.d.user = renderer;
	renderer->gl2.d.lockAspectRatio = true;
	renderer->gl2.d.lockIntegerScaling = true;
	renderer->gl2.d.filter = false;
	renderer->gl2.d.swap = mGLCommonSwap;
	renderer->gl2.d.init(&renderer->gl2.d, 0);

	// Set base layer dimensions
	struct mRectangle dims = { .x = 0, .y = 0, .width = width, .height = height };
	renderer->gl2.d.setLayerDimensions(&renderer->gl2.d, VIDEO_LAYER_IMAGE, &dims);

	// Store base resolution so `mGLES2ContextResized` can lock properly.
	renderer->gl2.width = width;
	renderer->gl2.height = height;

	double dpr = emscripten_get_device_pixel_ratio();
	int pixelWidth = width * dpr;
	int pixelHeight = height * dpr;
	renderer->gl2.d.contextResized(&renderer->gl2.d, pixelWidth, pixelHeight, 0, 0);

	return true;
}

EMSCRIPTEN_KEEPALIVE void loadShader(char* shaderPath) {
	if (!renderer->glCtx) {
		return;
	}
	beginCoreAccess();
	if (renderer->customShader.passes) {
		mGLES2ShaderDetach(&renderer->gl2);
		mGLES2ShaderFree(&renderer->customShader);
	}

	struct VDir* currentShaderDir = VDirOpen(shaderPath);
	if (!currentShaderDir) {
		endCoreAccess();
		return;
	}
	if (mGLES2ShaderLoad(&renderer->customShader, currentShaderDir)) {
		mGLES2ShaderAttach(&renderer->gl2, (struct mGLES2Shader*) renderer->customShader.passes,
		                   renderer->customShader.nPasses);
	}
	currentShaderDir->close(currentShaderDir);
	endCoreAccess();
}

EMSCRIPTEN_KEEPALIVE void unloadShader() {
	if (renderer->glCtx && renderer->customShader.passes) {
		beginCoreAccess();
		mGLES2ShaderDetach(&renderer->gl2);
		mGLES2ShaderFree(&renderer->customShader);
		endCoreAccess();
	}
}

EMSCRIPTEN_KEEPALIVE bool loadGame(const char* name, const char* savePathOverride) {
	quitGame();
	renderer->core = mCoreFind(name);
	if (!renderer->core) {
		return false;
	}
	renderer->core->init(renderer->core);
	renderer->core->opts.savegamePath = strdup("/data/saves");
	renderer->core->opts.savestatePath = strdup("/data/states");
	renderer->core->opts.cheatsPath = strdup("/data/cheats");
	renderer->core->opts.screenshotPath = strdup("/data/screenshots");
	renderer->core->opts.patchPath = strdup("/data/patches");
	renderer->core->opts.audioBuffers = renderer->audio.samples;

	mCoreConfigInit(&renderer->core->config, "wasm");
	struct mCoreOptions defaultConfigOpts = { .useBios = true,
	                                          .rewindEnable = renderer->rewindEnable,
	                                          .frameskip = renderer->frameSkip,
	                                          .rewindBufferCapacity = renderer->rewindBufferCapacity,
	                                          .rewindBufferInterval = renderer->rewindBufferInterval,
	                                          .videoSync = renderer->videoSync,
	                                          .audioSync = renderer->audioSync,
	                                          .fpsTarget = renderer->baseFpsTarget * renderer->fastForwardMultiplier,
	                                          .volume = renderer->volume,
	                                          .logLevel = mLOG_WARN | mLOG_ERROR | mLOG_FATAL };

	mCoreInitConfig(renderer->core, PORT);
	mCoreConfigLoadDefaults(&renderer->core->config, &defaultConfigOpts);
	mCoreLoadConfig(renderer->core);

	if (!mCoreLoadFile(renderer->core, name)) {
		mCoreConfigDeinit(&renderer->core->config);
		renderer->core->deinit(renderer->core);
		renderer->core = NULL;
		return false;
	}
	mCoreConfigSetDefaultIntValue(&renderer->core->config, "timestepSync", renderer->timestepSync);
	mCoreConfigSetDefaultValue(&renderer->core->config, "idleOptimization", "detect");
	renderer->core->reloadConfigOption(renderer->core, "idleOptimization", &renderer->core->config);
	mCoreConfigSetDefaultIntValue(&renderer->core->config, "allowOpposingDirections", true);
	renderer->core->reloadConfigOption(renderer->core, "allowOpposingDirections", &renderer->core->config);
	mCoreConfigSetDefaultIntValue(&renderer->core->config, "threadedVideo", renderer->threadedVideo);
	renderer->core->reloadConfigOption(renderer->core, "threadedVideo", &renderer->core->config);
	mInputMapInit(&renderer->core->inputMap, &GBAInputInfo);
	mDirectorySetMapOptions(&renderer->core->dirs, &renderer->core->opts);

	if (savePathOverride)
		mCoreLoadSaveFile(renderer->core, savePathOverride, false);
	else
		mCoreAutoloadSave(renderer->core);

	mCoreAutoloadCheats(renderer->core);
	mCoreAutoloadPatch(renderer->core);
	copyBindings(&renderer->core->inputMap);

	renderer->core->setAudioBufferSize(renderer->core, renderer->audio.samples);

	renderer->core->reset(renderer->core);

	unsigned w, h;
	renderer->core->currentVideoSize(renderer->core, &w, &h);
	if (!mGLES2Init(renderer, w, h)) {
		quitGame();
		return false;
	}
	renderer->core->setVideoBuffer(renderer->core, renderer->outputBuffer, w);
#ifdef DISABLE_THREADING
	// The reset normally performed by mCoreThreadStart selects the video renderer.
	renderer->core->reset(renderer->core);
#endif

	double dpr = emscripten_get_device_pixel_ratio();
	unsigned displayW = w * renderer->highResolutionScale * dpr;
	unsigned displayH = h * renderer->highResolutionScale * dpr;
	SDL_SetWindowSize(renderer->window, displayW, displayH);
	renderer->gl2.d.contextResized(&renderer->gl2.d, displayW, displayH, 0, 0);
	EM_ASM(
	    {
		    Module.canvas.width = $0;
		    Module.canvas.height = $1;
	    },
	    displayW, displayH);

	updateGamepad();
	emscripten_resume_main_loop();
	return true;
}

#ifndef DISABLE_THREADING
static bool setupLinkCore(int index, const char* romPath, const char* savePathOverride) {
	struct mCore* core = mCoreFind(romPath);
	if (!core) {
		return false;
	}

	core->init(core);
	core->opts.savegamePath = strdup("/data/saves");
	core->opts.savestatePath = strdup("/data/states");
	core->opts.cheatsPath = strdup("/data/cheats");
	core->opts.screenshotPath = strdup("/data/screenshots");
	core->opts.patchPath = strdup("/data/patches");
	core->opts.audioBuffers = renderer->audio.samples;

	mCoreConfigInit(&core->config, "wasm");
	struct mCoreOptions defaultConfigOpts = { .useBios = true,
	                                          .rewindEnable = false,
	                                          .rewindBufferCapacity = renderer->rewindBufferCapacity,
	                                          .rewindBufferInterval = renderer->rewindBufferInterval,
	                                          .videoSync = false,
	                                          .audioSync = false,
	                                          .fpsTarget = renderer->baseFpsTarget * renderer->fastForwardMultiplier,
	                                          .volume = renderer->volume,
	                                          .logLevel = mLOG_WARN | mLOG_ERROR | mLOG_FATAL };

	mCoreInitConfig(core, PORT);
	mCoreConfigLoadDefaults(&core->config, &defaultConfigOpts);
	mCoreLoadConfig(core);
	mCoreConfigSetDefaultIntValue(&core->config, "lockstepRunLoop", true);
	mCoreConfigSetDefaultIntValue(&core->config, "timestepSync", true);
	mCoreConfigSetDefaultValue(&core->config, "idleOptimization", "detect");
	mCoreConfigSetDefaultIntValue(&core->config, "allowOpposingDirections", true);
	mCoreConfigSetDefaultIntValue(&core->config, "threadedVideo", false);
	core->reloadConfigOption(core, "idleOptimization", &core->config);
	core->reloadConfigOption(core, "allowOpposingDirections", &core->config);
	core->reloadConfigOption(core, "threadedVideo", &core->config);

	mInputMapInit(&core->inputMap, &GBAInputInfo);
	mDirectorySetMapOptions(&core->dirs, &core->opts);

	if (!mCoreLoadFile(core, romPath)) {
		mCoreConfigDeinit(&core->config);
		mInputMapDeinit(&core->inputMap);
		core->deinit(core);
		return false;
	}

	if (savePathOverride && strlen(savePathOverride)) {
		mCoreLoadSaveFile(core, savePathOverride, false);
	} else {
		mCoreAutoloadSave(core);
	}
	mCoreAutoloadCheats(core);
	mCoreAutoloadPatch(core);
	copyBindings(&core->inputMap);

	unsigned w, h;
	core->currentVideoSize(core, &w, &h);
	linkSession->outputBuffers[index] = calloc(w * h, sizeof(mColor));
	if (!linkSession->outputBuffers[index]) {
		mCoreConfigDeinit(&core->config);
		mInputMapDeinit(&core->inputMap);
		core->deinit(core);
		return false;
	}
	core->setVideoBuffer(core, linkSession->outputBuffers[index], w);
	core->setAudioBufferSize(core, renderer->audio.samples);

	mLockstepThreadUserInit(&linkSession->users[index].d, NULL);
	linkSession->users[index].requestedId = index;
	linkSession->users[index].d.d.requestedId = linkRequestedId;
	GBASIOLockstepDriverCreate(&linkSession->sioDrivers[index], &linkSession->users[index].d.d);
	GBASIOLockstepCoordinatorAttach(&linkSession->coordinator, &linkSession->sioDrivers[index]);
	core->setPeripheral(core, mPERIPH_GBA_LINK_PORT, &linkSession->sioDrivers[index].d);

	core->reset(core);
	linkSession->cores[index] = core;
	return true;
}

EMSCRIPTEN_KEEPALIVE bool linkLocalStartSession(const char* player1RomPath, const char* player1SavePath,
                                                const char* player2RomPath, const char* player2SavePath) {
	if (!renderer || !player1RomPath || !player2RomPath) {
		return false;
	}

	quitGame();
	linkSession = calloc(1, sizeof(mEmscriptenLinkSession));
	if (!linkSession) {
		return false;
	}

	linkSession->playerCount = 2;
	linkSession->activePlayer = 1;
	GBASIOLockstepCoordinatorInit(&linkSession->coordinator);

	if (!setupLinkCore(0, player1RomPath, player1SavePath)) {
		destroyLinkSession();
		return false;
	}
	if (!setupLinkCore(1, player2RomPath, player2SavePath)) {
		destroyLinkSession();
		return false;
	}

	unsigned w, h;
	linkSession->cores[0]->currentVideoSize(linkSession->cores[0], &w, &h);
	renderer->core = linkSession->cores[0];
	if (!mGLES2Init(renderer, w, h)) {
		destroyLinkSession();
		return false;
	}
	SDL_SetWindowSize(renderer->window, w, h);
	EM_ASM(
	    {
		    const dpr = window.devicePixelRatio || 1;
		    Module.canvas.width = $0 * dpr;
		    Module.canvas.height = $1 * dpr;
	    },
	    w, h);

	for (int i = 0; i < linkSession->playerCount; ++i) {
		linkSession->threads[i] = malloc(sizeof(struct mCoreThread));
		if (!linkSession->threads[i]) {
			destroyLinkSession();
			return false;
		}
		memset(linkSession->threads[i], 0, sizeof(struct mCoreThread));
		linkSession->threads[i]->core = linkSession->cores[i];
		linkSession->threads[i]->userData = &linkSession->inputKeys[i];
		linkSession->threads[i]->frameCallback = applyThreadInput;
		linkSession->threads[i]->logger.logger = &logCtx;
		linkSession->users[i].d.thread = linkSession->threads[i];
		if (!mCoreThreadStart(linkSession->threads[i])) {
			destroyLinkSession();
			return false;
		}
	}

	if (!mSDLInitAudio(&renderer->audio, linkSession->threads[0])) {
		destroyLinkSession();
		return false;
	}
	linkSession->running = true;
	setLinkAudioPlayer(1);
	mSDLResumeAudio(&renderer->audio);

	updateGamepad();
	emscripten_resume_main_loop();
	return true;
}

EMSCRIPTEN_KEEPALIVE void linkLocalStopSession(void) {
	destroyLinkSession();
	if (!renderer->core) {
		emscripten_pause_main_loop();
	}
}

EMSCRIPTEN_KEEPALIVE void linkLocalSetActivePlayer(int player) {
	if (linkPlayerIndexValid(player) && linkSession->running && player != linkSession->activePlayer) {
		SDL_FlushEvents(SDL_KEYDOWN, SDL_KEYUP);
		renderer->input.keyboardKeys = renderer->input.directKeys = 0;
		resetGamepadInput();
		linkSession->activePlayer = player;
		setLinkAudioPlayer(player);
	}
}

EMSCRIPTEN_KEEPALIVE int linkLocalGetActivePlayer(void) {
	return linkSession ? linkSession->activePlayer : 0;
}

EMSCRIPTEN_KEEPALIVE int linkLocalIsRunning(void) {
	return linkSession && linkSession->running;
}
#else
EMSCRIPTEN_KEEPALIVE bool linkLocalStartSession(const char* rom1, const char* save1, const char* rom2,
                                                const char* save2) {
	UNUSED(rom1);
	UNUSED(save1);
	UNUSED(rom2);
	UNUSED(save2);
	return false;
}
EMSCRIPTEN_KEEPALIVE void linkLocalStopSession(void) { }
EMSCRIPTEN_KEEPALIVE void linkLocalSetActivePlayer(int player) {
	UNUSED(player);
}
EMSCRIPTEN_KEEPALIVE int linkLocalGetActivePlayer(void) {
	return 0;
}
EMSCRIPTEN_KEEPALIVE int linkLocalIsRunning(void) {
	return false;
}
#endif

EMSCRIPTEN_KEEPALIVE bool saveStateSlot(int slot, int flags) {
	if (!renderer->core) {
		return false;
	}
	return mCoreSaveState(renderer->core, slot, flags);
}

EMSCRIPTEN_KEEPALIVE bool loadStateSlot(int slot, int flags) {
	if (!renderer->core) {
		return false;
	}
	return mCoreLoadState(renderer->core, slot, flags);
}

// Function to ensure all callbacks execute on the main thread
EMSCRIPTEN_KEEPALIVE void
addCoreCallbacks(void (*alarmCallbackPtr)(void*), void (*coreCrashedCallbackPtr)(void*),
                 void (*keysReadCallbackPtr)(void*), void (*saveDataUpdatedCallbackPtr)(void*),
                 void (*videoFrameEndedCallbackPtr)(void*), void (*videoFrameStartedCallbackPtr)(void*),
                 void (*autoSaveStateCapturedCallbackPtr)(void*), void (*autoSaveStateLoadedCallbackPtr)(void*),
                 void (*gamepadConnectedCallbackPtr)(void*), void (*gamepadDisconnectedCallbackPtr)(void*)) {
	struct mCoreCallbacks callbacks = { };

#ifdef DISABLE_THREADING
	// These run on the browser thread, on the core's stack. JS must schedule
	// destructive operations (e.g. changing ROMs) after the callback returns.
	callbacks.alarm = alarmCallbackPtr;
	callbacks.coreCrashed = coreCrashedCallbackPtr;
	callbacks.keysRead = keysReadCallbackPtr;
	callbacks.savedataUpdated = saveDataUpdatedCallbackPtr;
	callbacks.videoFrameEnded = videoFrameEndedCallbackPtr;
	callbacks.videoFrameStarted = videoFrameStartedCallbackPtr;
#else
	// store original function pointers
	if (alarmCallbackPtr)
		callbackStorage.alarm = alarmCallbackPtr;
	if (coreCrashedCallbackPtr)
		callbackStorage.coreCrashed = coreCrashedCallbackPtr;
	if (keysReadCallbackPtr)
		callbackStorage.keysRead = keysReadCallbackPtr;
	if (saveDataUpdatedCallbackPtr)
		callbackStorage.savedataUpdated = saveDataUpdatedCallbackPtr;
	if (videoFrameEndedCallbackPtr)
		callbackStorage.videoFrameEnded = videoFrameEndedCallbackPtr;
	if (videoFrameStartedCallbackPtr)
		callbackStorage.videoFrameStarted = videoFrameStartedCallbackPtr;

	// assign wrapped functions
	if (alarmCallbackPtr)
		callbacks.alarm = wrapped_alarm;
	if (coreCrashedCallbackPtr)
		callbacks.coreCrashed = wrapped_coreCrashed;
	if (keysReadCallbackPtr)
		callbacks.keysRead = wrapped_keysRead;
	if (saveDataUpdatedCallbackPtr)
		callbacks.savedataUpdated = wrapped_savedataUpdated;
	if (videoFrameEndedCallbackPtr)
		callbacks.videoFrameEnded = wrapped_videoFrameEnded;
	if (videoFrameStartedCallbackPtr)
		callbacks.videoFrameStarted = wrapped_videoFrameStarted;
#endif
	callbackStorage.autoSaveStateCaptured = autoSaveStateCapturedCallbackPtr;
	callbackStorage.autoSaveStateLoaded = autoSaveStateLoadedCallbackPtr;
	callbackStorage.gamepadConnected = gamepadConnectedCallbackPtr;
	callbackStorage.gamepadDisconnected = gamepadDisconnectedCallbackPtr;

#ifndef DISABLE_THREADING
	if (linkSession && linkSession->running) {
		for (int i = 0; i < linkSession->playerCount; ++i) {
			struct mCore* core = linkSession->cores[i];
			if (!core) {
				continue;
			}

			core->clearCoreCallbacks(core);
			if (linkSession->threads[i])
				mCoreThreadAddCoreCallbacks(linkSession->threads[i]);
			core->addCoreCallbacks(core, &callbacks);
		}
		return;
	}
#endif

	if (renderer->core) {
		// clear core callbacks
		renderer->core->clearCoreCallbacks(renderer->core);

#ifndef DISABLE_THREADING
		// the thread has its own suite of callbacks where ours should overlay on top,
		// after clearing the current core callbacks since there is not a mechanism to
		// filter the callbacks, we need to re-add the thread callbacks
		if (renderer->thread)
			mCoreThreadAddCoreCallbacks(renderer->thread);
#endif

		renderer->core->addCoreCallbacks(renderer->core, &callbacks);
	}
}

EMSCRIPTEN_KEEPALIVE void setLogCallback(void (*logCallbackPtr)(int, const char*, const char*)) {
	logCallback = logCallbackPtr;
	logCtx.filter = logCallbackPtr ? NULL : &logFilter;
}

EMSCRIPTEN_KEEPALIVE void setIntegerCoreSetting(char* settingName, int value) {
	if (strcmp(settingName, "gamepadInputEnabled") == 0) {
		if ((value == true || value == false) && renderer->gamepadInputEnabled != value) {
			renderer->gamepadInputEnabled = value;
			resetGamepadInput();
		}
		return;
	}
#ifdef DISABLE_THREADING
	if (strcmp(settingName, "threadedVideo") == 0 || (strcmp(settingName, "baseFpsTarget") == 0 && value <= 0)) {
		return;
	}
#endif
	// set renderer settings
	if (strcmp(settingName, "audioSampleRate") == 0 && value >= 0) {
		renderer->audio.sampleRate = value;
	} else if (strcmp(settingName, "audioBufferSize") == 0 && value >= 0) {
		renderer->audio.samples = value;
	} else if (strcmp(settingName, "videoSync") == 0 && (value == true || value == false)) {
		renderer->videoSync = value;
	} else if (strcmp(settingName, "audioSync") == 0 && (value == true || value == false)) {
		renderer->audioSync = value;
	} else if (strcmp(settingName, "threadedVideo") == 0 && (value == true || value == false)) {
		renderer->threadedVideo = value;
	} else if (strcmp(settingName, "rewindEnable") == 0 && (value == true || value == false)) {
		renderer->rewindEnable = value;
	} else if (strcmp(settingName, "rewindBufferCapacity") == 0 && value > 0) {
		renderer->rewindBufferCapacity = value;
	} else if (strcmp(settingName, "rewindBufferInterval") == 0 && value > 0) {
		renderer->rewindBufferInterval = value;
	} else if (strcmp(settingName, "frameSkip") == 0 && value >= 0) {
		renderer->frameSkip = value;
	} else if (strcmp(settingName, "baseFpsTarget") == 0 && value >= 0) {
		renderer->baseFpsTarget = value;
	} else if (strcmp(settingName, "timestepSync") == 0 && (value == true || value == false)) {
		renderer->timestepSync = value;
	} else if (strcmp(settingName, "showFpsCounter") == 0 && (value == true || value == false)) {
		renderer->showFpsCounter = value;
	} else if (strcmp(settingName, "autoSaveStateEnable") == 0 && (value == true || value == false)) {
		renderer->autoSaveStateEnable = value;
	} else if (strcmp(settingName, "restoreAutoSaveStateOnLoad") == 0 && (value == true || value == false)) {
		renderer->restoreAutoSaveStateOnLoad = value;
	} else if (strcmp(settingName, "autoSaveStateTimerIntervalSeconds") == 0 && value > 0) {
		renderer->autoSaveStateTimer.intervalSeconds = value;
	} else if (strcmp(settingName, "highResolutionScale") == 0 && value > 0) {
		renderer->highResolutionScale = value;
	}

#ifndef DISABLE_THREADING
	if (linkSession && linkSession->running) {
		for (int i = 0; i < linkSession->playerCount; ++i) {
			struct mCore* core = linkSession->cores[i];
			struct mCoreThread* thread = linkSession->threads[i];
			if (!core) {
				continue;
			}

			if (strcmp(settingName, "allowOpposingDirections") == 0 && (value == true || value == false)) {
				mCoreConfigSetDefaultIntValue(&core->config, "allowOpposingDirections", value);
				core->reloadConfigOption(core, "allowOpposingDirections", &core->config);
			} else if (strcmp(settingName, "frameSkip") == 0 && value >= 0) {
				mCoreConfigSetDefaultIntValue(&core->config, "frameskip", renderer->frameSkip);
				core->reloadConfigOption(core, "frameskip", &core->config);
			} else if (strcmp(settingName, "baseFpsTarget") == 0 && value >= 0.0 && thread) {
				thread->impl->sync.fpsTarget = (double) value * renderer->fastForwardMultiplier;
				mCoreConfigSetDefaultFloatValue(&core->config, "fpsTarget",
				                                (double) value * renderer->fastForwardMultiplier);
				core->reloadConfigOption(core, "fpsTarget", &core->config);
			}
		}
		return;
	}

#endif
	// core settings when running
	if (renderer->core) {
		if (strcmp(settingName, "allowOpposingDirections") == 0 && (value == true || value == false)) {
			mCoreConfigSetDefaultIntValue(&renderer->core->config, "allowOpposingDirections", value);
			renderer->core->reloadConfigOption(renderer->core, "allowOpposingDirections", &renderer->core->config);
		} else if (strcmp(settingName, "rewindBufferCapacity") == 0 && value > 0) {
			renderer->core->opts.rewindBufferCapacity = value;
#ifdef DISABLE_THREADING
			mCoreRewindContextDeinit(&renderer->rewind);
#else
			if (renderer->thread)
				mCoreThreadRewindParamsChanged(renderer->thread);
#endif
			mCoreConfigSetDefaultIntValue(&renderer->core->config, "rewindBufferCapacity", value);
			renderer->core->reloadConfigOption(renderer->core, "rewindBufferCapacity", &renderer->core->config);
		} else if (strcmp(settingName, "rewindBufferInterval") == 0 && value > 0) {
			renderer->core->opts.rewindBufferInterval = value;
			mCoreConfigSetDefaultIntValue(&renderer->core->config, "rewindBufferInterval", value);
			renderer->core->reloadConfigOption(renderer->core, "rewindBufferInterval", &renderer->core->config);
		} else if (strcmp(settingName, "frameSkip") == 0 && value >= 0) {
			mCoreConfigSetDefaultIntValue(&renderer->core->config, "frameskip", renderer->frameSkip);
			renderer->core->reloadConfigOption(renderer->core, "frameskip", &renderer->core->config);
		} else if (strcmp(settingName, "threadedVideo") == 0 && (value == true || value == false)) {
			mCoreConfigSetDefaultIntValue(&renderer->core->config, "threadedVideo", value);
			renderer->core->reloadConfigOption(renderer->core, "threadedVideo", &renderer->core->config);
		} else if (strcmp(settingName, "rewindEnable") == 0 && (value == true || value == false)) {
			renderer->core->opts.rewindEnable = value;
#ifdef DISABLE_THREADING
			if (!value) {
				mCoreRewindContextDeinit(&renderer->rewind);
				renderer->rewinding = false;
			}
#else
			if (renderer->thread)
				mCoreThreadRewindParamsChanged(renderer->thread);
#endif
			mCoreConfigSetDefaultIntValue(&renderer->core->config, "rewindEnable", value);
			renderer->core->reloadConfigOption(renderer->core, "rewindEnable", &renderer->core->config);
		} else if (strcmp(settingName, "baseFpsTarget") == 0 && value >= 0.0) {
#ifdef DISABLE_THREADING
			renderer->core->opts.fpsTarget = value * renderer->fastForwardMultiplier;
#else
			if (renderer->thread)
				renderer->thread->impl->sync.fpsTarget = (double) value * renderer->fastForwardMultiplier;
#endif
			mCoreConfigSetDefaultFloatValue(&renderer->core->config, "fpsTarget",
			                                (double) value * renderer->fastForwardMultiplier);
			renderer->core->reloadConfigOption(renderer->core, "fpsTarget", &renderer->core->config);
		} else if (strcmp(settingName, "timestepSync") == 0 && (value == true || value == false)) {
			mCoreConfigSetDefaultIntValue(&renderer->core->config, "timestepSync", value);
			renderer->core->reloadConfigOption(renderer->core, "timestepSync", &renderer->core->config);
		} else if (strcmp(settingName, "highResolutionScale") == 0 && value > 0) {
			unsigned w, h;
			renderer->core->currentVideoSize(renderer->core, &w, &h);
			double dpr = emscripten_get_device_pixel_ratio();
			w = w * renderer->highResolutionScale * dpr;
			h = h * renderer->highResolutionScale * dpr;
			SDL_SetWindowSize(renderer->window, w, h);
			renderer->gl2.d.contextResized(&renderer->gl2.d, w, h, 0, 0);
			EM_ASM(
			    {
				    Module.canvas.width = $0;
				    Module.canvas.height = $1;
			    },
			    w, h);
		}

		// thread settings when running
#ifndef DISABLE_THREADING
		if (renderer->thread && (value == true || value == false)) {
			mCoreThreadInterrupt(renderer->thread);
			if (strcmp(settingName, "videoSync") == 0) {
				renderer->thread->impl->sync.videoFrameWait = value;
			} else if (strcmp(settingName, "audioSync") == 0) {
				renderer->thread->impl->sync.audioWait = value;
			}
			mCoreThreadContinue(renderer->thread);
		}
#endif
	}
}

/*
 * Rendering utilities and emscripten main rendering loop
 */

// keypress utilities
static void handleKeypressCore(const struct SDL_KeyboardEvent* event) {
	if (event->keysym.sym == SDLK_f && renderer->fastForwardMultiplier == 1) {
		updateFastForward(event->type == SDL_KEYDOWN ? 2 : 1);
		return;
	}
	if (event->keysym.sym == SDLK_r) {
		toggleRewind(event->type == SDL_KEYDOWN);
		return;
	}
	struct mCore* core = activeInputCore();
	if (!core || event->repeat) {
		return;
	}
	uint32_t bit = keyBit(mInputMapKey(&core->inputMap, SDL_BINDING_KEY, event->keysym.sym));
	if (event->type == SDL_KEYUP) {
		renderer->input.keyboardKeys &= ~bit;
	} else if (!(event->keysym.mod & ~(KMOD_NUM | KMOD_CAPS))) {
		renderer->input.keyboardKeys |= bit;
	}
	applyInput();
}

// fps utilities
void updateFPS() {
	double now = emscripten_get_now();

	if (renderer->fpsCounter.lastTime == 0) {
		renderer->fpsCounter.lastTime = now;
		return;
	}

	renderer->fpsCounter.frames++;

	double elapsed = now - renderer->fpsCounter.lastTime;
	if (elapsed >= 1000.0) { // every ~1 second
		renderer->fpsCounter.fps = (double) renderer->fpsCounter.frames * 1000.0 / elapsed;
		renderer->fpsCounter.frames = 0;
		renderer->fpsCounter.lastTime = now;
	}
}

// auto save state utilities
void updateAutoSaveState() {
	double now = emscripten_get_now();

	if (renderer->autoSaveStateTimer.lastTime == 0) {
		renderer->autoSaveStateTimer.lastTime = now;
		return;
	}

	double elapsed = now - renderer->autoSaveStateTimer.lastTime;
	if (elapsed >= renderer->autoSaveStateTimer.intervalSeconds * 1000) {
		bool successfulAutoSave = autoSaveState();
		if (successfulAutoSave) {
			renderer->autoSaveStateTimer.lastTime = now;
			if (callbackStorage.autoSaveStateCaptured)
				callbackStorage.autoSaveStateCaptured(NULL);
		}
	}
}

// emscripten main run loop
void runLoop() {
	if (!activeInputCore()) {
		emscripten_pause_main_loop();
		return;
	}
	union SDL_Event event;
	while (SDL_PollEvent(&event)) {
		switch (event.type) {
		case SDL_CONTROLLERDEVICEADDED:
		case SDL_CONTROLLERDEVICEREMOVED:
			updateGamepad();
			break;
		case SDL_KEYDOWN:
		case SDL_KEYUP:
			handleKeypressCore(&event.key);
			break;
		}
	}
	pollGamepad();

#ifndef DISABLE_THREADING
	if (linkSession && linkSession->running) {
		if (linkPlayerIndexValid(linkSession->activePlayer)) {
			int index = linkSession->activePlayer - 1;
			struct mCore* core = linkSession->cores[index];
			if (core && linkSession->outputBuffers[index]) {
				if (renderer->showFpsCounter) {
					drawFPSOverlayIntoOutputBuffer(2, 2, gOutputBufW, gOutputBufH,
					                               (uint8_t*) linkSession->outputBuffers[index],
					                               renderer->fpsCounter.fps);
				}
				renderer->gl2.d.setImage(&renderer->gl2.d, VIDEO_LAYER_IMAGE, linkSession->outputBuffers[index]);
				renderer->gl2.d.drawFrame(&renderer->gl2.d);
				renderer->gl2.d.swap(&renderer->gl2.d);
			}
		}
		if (renderer->showFpsCounter)
			updateFPS();
		return;
	}
#endif

	if (renderer->core) {
#ifdef DISABLE_THREADING
		if (!renderer->audio.core) {
			if (!mSDLInitAudio(&renderer->audio, NULL)) {
				quitGame();
				return;
			}
			renderer->audio.core = renderer->core;
#else
		if (!renderer->thread) {
			renderer->thread = malloc(sizeof(struct mCoreThread));
			memset(renderer->thread, 0, sizeof(struct mCoreThread));

			renderer->thread->core = renderer->core;
			renderer->thread->userData = &renderer->input.coreKeys;
			renderer->thread->frameCallback = applyThreadInput;
			renderer->thread->logger.logger = &logCtx;
			bool didFail = !mCoreThreadStart(renderer->thread);
			if (didFail)
				EM_ASM({ console.error("thread instantiation failed") });

			mSDLInitAudio(&renderer->audio, renderer->thread);
#endif
			updateFastForward(renderer->fastForwardMultiplier);
			mSDLResumeAudio(&renderer->audio);

			if (renderer->restoreAutoSaveStateOnLoad) {
				bool successfulLoad = loadAutoSaveState();
				if (successfulLoad && callbackStorage.autoSaveStateLoaded) {
					callbackStorage.autoSaveStateLoaded(NULL);
				}
			}
		}

#ifndef DISABLE_THREADING
		if (mCoreThreadIsActive(renderer->thread))
#endif
		{
#ifdef DISABLE_THREADING
			struct mCore* core = renderer->core;
			double now = emscripten_get_now();
			if (renderer->lastTick) {
				renderer->pendingFrames += (now - renderer->lastTick) * core->opts.fpsTarget / 1000.0;
			} else {
				renderer->pendingFrames = 1;
			}
			renderer->lastTick = now;
			// Drop stale work after a suspended tab, but carry fractional frames between ticks.
			if (renderer->pendingFrames > 20) {
				renderer->pendingFrames = 20;
			}
			bool haveFrame = false;
			while (renderer->pendingFrames >= 1) {
				--renderer->pendingFrames;
				if (renderer->rewindEnable) {
					struct mCoreRewindContext* rewind = &renderer->rewind;
					if (!rewind->currentState) {
						mCoreRewindContextInit(rewind, renderer->rewindBufferCapacity, false);
					}
					if (renderer->rewinding) {
						if (!mCoreRewindRestore(rewind, core, 1)) {
							renderer->pendingFrames = 0;
							break;
						}
					} else if (--rewind->rewindFrameCounter <= 0) {
						mCoreRewindAppend(rewind, core);
						rewind->rewindFrameCounter = renderer->rewindBufferInterval;
					}
				}
				core->runFrame(core);
				haveFrame = true;
			}
#else
			bool haveFrame = mCoreSyncWaitFrameStart(&renderer->thread->impl->sync);
#endif
			if (haveFrame) {
				if (renderer->showFpsCounter) {
					drawFPSOverlayIntoOutputBuffer(2, 2, gOutputBufW, gOutputBufH, (uint8_t*) renderer->outputBuffer,
					                               renderer->fpsCounter.fps);
				}
				renderer->gl2.d.setImage(&renderer->gl2.d, VIDEO_LAYER_IMAGE, renderer->outputBuffer);
			}
#ifndef DISABLE_THREADING
			mCoreSyncWaitFrameEnd(&renderer->thread->impl->sync);
#endif
		}

		renderer->gl2.d.drawFrame(&renderer->gl2.d);
		renderer->gl2.d.swap(&renderer->gl2.d);

		if (renderer->showFpsCounter)
			updateFPS();
		if (renderer->autoSaveStateEnable)
			updateAutoSaveState();
	}
}

/*
 * Initialization and main method (entrypoint)
 */

void _log(struct mLogger* logger, int category, enum mLogLevel level, const char* format, va_list args) {
	UNUSED(logger);

	char buffer[2048];
	const char* categoryName = mLogCategoryName(category);

	vsnprintf(buffer, sizeof(buffer), format, args);

	if (!categoryName) {
		categoryName = "";
	}

	if (!logCallback) {
		if (categoryName[0]) {
			printf("%s: %s\n", categoryName, buffer);
		} else {
			printf("%s\n", buffer);
		}
		return;
	}

#ifdef DISABLE_THREADING
	logCallback((int) level, categoryName, buffer);
#else
	wrapped_log((int) level, categoryName, buffer);
#endif
}

EMSCRIPTEN_KEEPALIVE void setupConstants(void) {
#ifdef DISABLE_THREADING
	const char* buildVariant = "single-threaded";
#else
	const char* buildVariant = "threaded";
#endif
	EM_ASM(({
		       Module.version = {
			       gitCommit : UTF8ToString($0),
			       gitShort : UTF8ToString($1),
			       gitBranch : UTF8ToString($2),
			       gitRevision : $3,
			       binaryName : UTF8ToString($4),
			       projectName : UTF8ToString($5),
			       projectVersion : UTF8ToString($6),
			       buildVariant : UTF8ToString($7)
		       };
	       }),
	       gitCommit, gitCommitShort, gitBranch, gitRevision, binaryName, projectName, projectVersion, buildVariant);
}

CONSTRUCTOR(premain) {
	setupConstants();
}

static int SDLCALL filterInputEvent(void* userdata, SDL_Event* event) {
	UNUSED(userdata);
	if (event->type != SDL_KEYDOWN && event->type != SDL_KEYUP) {
		return 1;
	}

	switch (event->key.keysym.sym) {
	case SDLK_TAB: // ignored for a11y during gameplay
	case SDLK_SPACE:
		return 0; // Value will be ignored
	default:
		return 1;
	};
}

int main() {
	renderer = malloc(sizeof(struct mEmscriptenRenderer));
	memset(renderer, 0, sizeof(struct mEmscriptenRenderer));
	renderer->input.padNeedsNeutral = true;

	mInputMapInit(&renderer->input.bindingMap, &GBAInputInfo);
	mSDLInitBindingsGBA(&renderer->input.bindingMap);
	mInputMapInit(&renderer->input.defaultBindingMap, &GBAInputInfo);
	mSDLInitBindingsGBA(&renderer->input.defaultBindingMap);

	renderer->audio.sampleRate = 48000;
	renderer->audio.samples = 1024;
	renderer->baseFpsTarget = 60.0;
	renderer->rewindBufferCapacity = 600;
	renderer->rewindBufferInterval = 1;
	renderer->fastForwardMultiplier = 1;
	renderer->volume = 0x100;
	renderer->videoSync = false;
	renderer->audioSync = false;
	renderer->timestepSync = true;
	renderer->threadedVideo = false;
	renderer->rewindEnable = true;
	renderer->showFpsCounter = false;
	renderer->fpsCounter.lastTime = 0;
	renderer->fpsCounter.fps = 0;
	renderer->fpsCounter.frames = 0;
	renderer->autoSaveStateEnable = true;
	renderer->restoreAutoSaveStateOnLoad = true;
	renderer->autoSaveStateTimer.lastTime = 0;
	renderer->autoSaveStateTimer.intervalSeconds = 30;
	renderer->highResolutionScale = 1;

	mLogFilterInit(&logFilter);
	logFilter.defaultLevels = 0;
	logCtx.filter = &logFilter;

	mLogSetDefaultLogger(&logCtx);

	SDL_Init(SDL_INIT_VIDEO);

	// exclude specific key events
	SDL_SetEventFilter(filterInputEvent, NULL);
	renderer->input.padAvailable = SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0;

	emscripten_set_main_loop(runLoop, 0, 1);

	free(renderer);
	return 0;
}
