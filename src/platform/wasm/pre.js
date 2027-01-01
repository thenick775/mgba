/* Copyright (c) 2013-2023 Jeffrey Pfau
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

Module.loadGame = (romPath, savePathOverride) => {
  const loadGame = cwrap("loadGame", "number", ["string", "string"]);

  if (loadGame(romPath, savePathOverride)) {
    const arr = romPath.split(".");
    arr.pop();

    const saveName = arr.join(".") + ".sav";
    const autoSaveStateName = arr.join(".") + "_auto.ss";

    Module.gameName = romPath;
    Module.saveName =
      savePathOverride ?? saveName.replace("/data/games/", "/data/saves/");
    Module.autoSaveStateName = autoSaveStateName.replace(
      "/data/games/",
      "/autosave/",
    );
    return true;
  }

  return false;
};

const pathExists = (path) => {
  try {
    return !!FS.lookupPath(path, { follow: true }).node;
  } catch {
    return false;
  }
};

Module.getSave = () => {
  const exists = pathExists(Module.saveName);

  return exists ? FS.readFile(Module.saveName) : null;
};

Module.listRoms = () => {
  return FS.readdir("/data/games/");
};

Module.listSaves = () => {
  return FS.readdir("/data/saves/");
};

Module.FSInit = () => {
  return new Promise((resolve, reject) => {
    FS.mkdir("/data");
    FS.mount(IDBFS, {}, "/data");

    // mount auto save directory, this should auto persist, while the data mount should not
    FS.mkdir("/autosave");
    FS.mount(IDBFS, { autoPersist: true }, "/autosave");

    // load data from IDBFS
    FS.syncfs(true, (err) => {
      if (err) {
        reject(new Error(`Error syncing app data from IndexedDB: ${err}`));
      }

      // When we read from indexedb, these directories may or may not exist.
      // If we mkdir and they already exist they throw, so just catch all of them.
      try {
        FS.mkdir("/data/saves");
      } catch (e) {}
      try {
        FS.mkdir("/data/states");
      } catch (e) {}
      try {
        FS.mkdir("/data/games");
      } catch (e) {}
      try {
        FS.mkdir("/data/cheats");
      } catch (e) {}
      try {
        FS.mkdir("/data/screenshots");
      } catch (e) {}
      try {
        FS.mkdir("/data/patches");
      } catch (e) {}

      resolve();
    });
  });
};

Module.FSSync = () => {
  return new Promise((resolve, reject) => {
    // write data to IDBFS
    FS.syncfs((err) => {
      if (err) {
        reject(new Error(`Error syncing app data to IndexedDB: ${err}`));
      }

      resolve();
    });
  });
};

Module.filePaths = () => {
  return {
    root: "/data",
    cheatsPath: "/data/cheats",
    gamePath: "/data/games",
    savePath: "/data/saves",
    saveStatePath: "/data/states",
    screenshotsPath: "/data/screenshots",
    patchPath: "/data/patches",
    autosave: "/autosave",
    shaderPath: "/shaders",
  };
};

Module.uploadSaveOrSaveState = (file, callback) => {
  const split = file.name.split(".");
  if (split.length < 2) {
    console.warn("unrecognized file extension: " + file.name);
    return;
  }
  const extension = split[split.length - 1].toLowerCase();

  let dir = null;
  if (extension == "sav") {
    dir = "/data/saves/";
  } else if (extension.startsWith("ss")) {
    dir = "/data/states/";
  } else {
    console.warn("unrecognized file extension: " + extension);
    return;
  }

  const reader = new FileReader();
  reader.onload = (e) => {
    FS.writeFile(dir + file.name, new Uint8Array(e.target.result));
    if (callback) {
      callback();
    }
  };

  reader.readAsArrayBuffer(file);
};

Module.uploadRom = (file, callback) => {
  const split = file.name.split(".");
  if (split.length < 2) {
    console.warn("unrecognized file extension: " + file.name);
    return;
  }
  const extension = split[split.length - 1].toLowerCase();

  let dir = null;
  if (["gba", "gbc", "gb", "zip", "7z"].includes(extension)) {
    dir = "/data/games/";
  } else {
    console.warn("unrecognized file extension: " + extension);
    return;
  }

  const reader = new FileReader();
  reader.onload = (e) => {
    FS.writeFile(dir + file.name, new Uint8Array(e.target.result));
    if (callback) {
      callback();
    }
  };

  reader.readAsArrayBuffer(file);
};

Module.uploadCheats = (file, callback) => {
  const split = file.name.split(".");
  if (split.length < 2) {
    console.warn("unrecognized file extension: " + file.name);
    return;
  }
  const extension = split[split.length - 1].toLowerCase();

  let dir = null;
  if (extension == "cheats") {
    dir = "/data/cheats/";
  } else {
    console.warn("unrecognized file extension: " + extension);
    return;
  }

  const reader = new FileReader();
  reader.onload = (e) => {
    FS.writeFile(dir + file.name, new Uint8Array(e.target.result));
    if (callback) {
      callback();
    }
  };

  reader.readAsArrayBuffer(file);
};

Module.uploadScreenshot = (file, callback) => {
  const split = file.name.split(".");
  if (split.length < 2) {
    console.warn("unrecognized file extension: " + file.name);
    return;
  }
  const extension = split[split.length - 1].toLowerCase();

  let dir = null;
  if (extension == "png") {
    dir = "/data/screenshots/";
  } else {
    console.warn("unrecognized file extension: " + extension);
    return;
  }

  const reader = new FileReader();
  reader.onload = (e) => {
    FS.writeFile(dir + file.name, new Uint8Array(e.target.result));
    if (callback) {
      callback();
    }
  };

  reader.readAsArrayBuffer(file);
};

Module.uploadPatch = (file, callback) => {
  const split = file.name.split(".");
  if (split.length < 2) {
    console.warn("unrecognized file extension: " + file.name);
    return;
  }
  const extension = split[split.length - 1].toLowerCase();

  let dir = null;
  if (["ips", "ups", "bps"].includes(extension)) {
    dir = "/data/patches/";
  } else {
    console.warn("unrecognized file extension: " + extension);
    return;
  }

  const reader = new FileReader();
  reader.onload = (e) => {
    FS.writeFile(dir + file.name, new Uint8Array(e.target.result));
    if (callback) {
      callback();
    }
  };

  reader.readAsArrayBuffer(file);
};

const keyBindings = new Map([
  ["A", 0],
  ["B", 1],
  ["SELECT", 2],
  ["START", 3],
  ["RIGHT", 4],
  ["LEFT", 5],
  ["UP", 6],
  ["DOWN", 7],
  ["R", 8],
  ["L", 9],
]);

Module.buttonPress = (name) => {
  const buttonPress = cwrap("buttonPress", null, ["number"]);
  buttonPress(keyBindings.get(name.toUpperCase()));
};

Module.buttonUnpress = (name) => {
  const buttonUnpress = cwrap("buttonUnpress", null, ["number"]);
  buttonUnpress(keyBindings.get(name.toUpperCase()));
};

// bindingName is the key name you want to associate to an input, ex. 'p' key binding -> 'a' input
// inputName is the name of the input to bind to, ex 'a', 'b', 'up' etc.
Module.bindKey = (bindingName, inputName) => {
  const bindKey = cwrap("bindKey", "boolean", ["string", "number"]);
  const input = keyBindings.get(inputName.toUpperCase());
  if (input === undefined) return false;

  return bindKey(bindingName, input);
};

const parseGamepadBinding = (bindingName) => {
  const getGamepadInputFromName = cwrap("getGamepadInputFromName", "number", [
    "number",
    "string",
  ]);

  const axis = bindingName.startsWith("-") || bindingName.startsWith("+");
  const index = getGamepadInputFromName(
    axis ? 1 : 0,
    axis ? bindingName.slice(1) : bindingName,
  );

  if (index < 0) return null;

  return { axis, index, direction: bindingName[0] === "+" ? 1 : 0 };
};

Module.bindGamepad = (bindingName, inputName) => {
  const bindInput = cwrap("bindInput", null, ["number", "number", "number"]);
  const bindGamepadAxis = cwrap("bindGamepadAxis", null, [
    "number",
    "number",
    "number",
  ]);

  const input = keyBindings.get(inputName.toUpperCase());
  if (input === undefined) return false;

  const binding = parseGamepadBinding(bindingName);
  if (!binding) return false;

  const { axis, index, direction } = binding;
  if (!axis) {
    bindInput(input, index, 1);
  } else {
    bindGamepadAxis(input, index, direction);
  }

  return true;
};

Module.getDefaultKeyBindings = () => {
  const getDefaultInputBinding = cwrap("getDefaultInputBinding", "number", [
    "number",
    "number",
  ]);
  const getKeyName = cwrap("getKeyName", "string", ["number"]);

  return [...keyBindings]
    .map(([name, input]) => ({
      name,
      key: getDefaultInputBinding(input, 0),
    }))
    .filter(({ key }) => key >= 0)
    .reduce(
      (bindings, { name, key }) => ({
        ...bindings,
        [name]: getKeyName(key),
      }),
      {},
    );
};

Module.getDefaultGamepadBindings = () => {
  const getDefaultInputBinding = cwrap("getDefaultInputBinding", "number", [
    "number",
    "number",
  ]);
  const getDefaultGamepadAxis = cwrap("getDefaultGamepadAxis", "number", [
    "number",
    "number",
  ]);
  const getGamepadInputName = cwrap("getGamepadInputName", "string", [
    "number",
    "number",
  ]);

  return [...keyBindings]
    .map(([name, input]) => {
      const button = getDefaultInputBinding(input, 1);
      const negativeAxis = getDefaultGamepadAxis(input, 0);
      const positiveAxis = getDefaultGamepadAxis(input, 1);

      const bindings = [
        button >= 0 ? getGamepadInputName(0, button) : undefined,
        negativeAxis >= 0
          ? `-${getGamepadInputName(1, negativeAxis)}`
          : undefined,
        positiveAxis >= 0
          ? `+${getGamepadInputName(1, positiveAxis)}`
          : undefined,
      ].filter((binding) => binding !== undefined);

      return { name, bindings };
    })
    .filter(({ bindings }) => bindings.length > 0)
    .reduce(
      (defaults, { name, bindings }) => ({
        ...defaults,
        [name]: bindings,
      }),
      {},
    );
};

Module.getGamepadBindingName = (bindingName) => {
  const getGamepadInputDisplayName = cwrap(
    "getGamepadInputDisplayName",
    "number",
    ["number", "number"],
  );

  const binding = parseGamepadBinding(bindingName);
  if (!binding) return null;

  const { axis, index, direction } = binding;
  const namePtr = getGamepadInputDisplayName(axis ? 1 : 0, index);
  const name = UTF8ToString(namePtr);

  return axis ? `${name} ${direction ? "+" : "-"}` : name;
};

Module.resetKeyBindings = () => {
  const resetInputBindings = cwrap("resetInputBindings", null, ["number"]);
  resetInputBindings(0);
};

Module.resetGamepadBindings = () => {
  const resetInputBindings = cwrap("resetInputBindings", null, ["number"]);
  resetInputBindings(1);
};

Module.getGamepadStatus = () => {
  const getGamepadName = cwrap("getGamepadName", "number", []);
  const namePtr = getGamepadName();

  if (!namePtr) return { state: "unavailable" };

  const name = UTF8ToString(namePtr);
  return name ? { state: "connected", name } : { state: "waiting" };
};

Module.pauseGame = () => {
  const pauseGame = cwrap("pauseGame", null, []);
  pauseGame();
};

Module.resumeGame = () => {
  const resumeGame = cwrap("resumeGame", null, []);
  resumeGame();
};

Module.pauseAudio = () => {
  const pauseAudio = cwrap("pauseAudio", null, []);
  pauseAudio();
};

Module.resumeAudio = () => {
  const resumeAudio = cwrap("resumeAudio", null, []);
  resumeAudio();
};

Module.getVolume = () => {
  const getVolume = cwrap("getVolume", "number", []);
  return getVolume();
};

Module.setVolume = (percent) => {
  const setVolume = cwrap("setVolume", null, ["number"]);
  setVolume(percent);
};

Module.getMainLoopTimingMode = () => {
  const getMainLoopTimingMode = cwrap("getMainLoopTimingMode", "number", []);
  return getMainLoopTimingMode();
};

Module.getMainLoopTimingValue = () => {
  const getMainLoopTimingValue = cwrap("getMainLoopTimingValue", "number", []);
  return getMainLoopTimingValue();
};

Module.setMainLoopTiming = (mode, value) => {
  const setMainLoopTiming = cwrap("setMainLoopTiming", "number", [
    "number",
    "number",
  ]);
  setMainLoopTiming(mode, value);
};

Module.quitGame = () => {
  const quitGame = cwrap("quitGame", null, []);
  quitGame();
};

Module.quitMgba = () => {
  const quitMgba = cwrap("quitMgba", null, []);
  quitMgba();
};

Module.quickReload = () => {
  const quickReload = cwrap("quickReload", null, []);
  quickReload();
};

Module.toggleInput = (toggle) => {
  const setEventEnable = cwrap("setEventEnable", null, ["boolean"]);
  setEventEnable(toggle);
};

Module.screenshot = (fileName) => {
  const screenshot = cwrap("screenshot", "boolean", ["string"]);
  return screenshot(fileName);
};

Module.saveState = (slot) => {
  const saveState = cwrap("saveState", "boolean", ["number"]);
  return saveState(slot);
};

Module.loadState = (slot) => {
  const loadState = cwrap("loadState", "boolean", ["number"]);
  return loadState(slot);
};

Module.forceAutoSaveState = () => {
  const autoSaveState = cwrap("autoSaveState", "boolean", []);
  return autoSaveState();
};

Module.loadAutoSaveState = () => {
  const loadAutoSaveState = cwrap("loadAutoSaveState", "boolean", []);
  return loadAutoSaveState();
};

Module.getAutoSaveState = () => {
  const exists = pathExists(Module.autoSaveStateName);

  return exists
    ? {
        autoSaveStateName: Module.autoSaveStateName,
        data: FS.readFile(Module.autoSaveStateName),
      }
    : null;
};

Module.uploadAutoSaveState = async (autoSaveStateName, data) => {
  return new Promise((resolve, reject) => {
    try {
      if (!(data instanceof Uint8Array)) {
        console.warn("Auto save state data must be a Uint8Array");
        return;
      }

      if (!autoSaveStateName.length) {
        console.warn("Auto save state file name invalid");
        return;
      }

      const path = `${autoSaveStateName}`;
      FS.writeFile(path, data);

      resolve();
    } catch (err) {
      reject(err);
    }
  });
};

Module.saveStateSlot = (slot, flags) => {
  var saveStateSlot = cwrap("saveStateSlot", "number", ["number", "number"]);
  Module.saveStateSlot = (slot, flags) => {
    if (flags === undefined) {
      flags = 0b111111;
    }
    return saveStateSlot(slot, flags);
  };
  return Module.saveStateSlot(slot, flags);
};

Module.loadStateSlot = (slot, flags) => {
  var loadStateSlot = cwrap("loadStateSlot", "number", ["number", "number"]);
  Module.loadStateSlot = (slot, flags) => {
    if (flags === undefined) {
      flags = 0b111101;
    }
    return loadStateSlot(slot, flags);
  };
  return Module.loadStateSlot(slot, flags);
};

Module.autoLoadCheats = () => {
  const autoLoadCheats = cwrap("autoLoadCheats", "bool", []);
  return autoLoadCheats();
};

Module.setFastForwardMultiplier = (multiplier) => {
  const setFastForwardMultiplier = cwrap("setFastForwardMultiplier", null, [
    "number",
  ]);
  setFastForwardMultiplier(multiplier);
};

Module.getFastForwardMultiplier = () => {
  const getFastForwardMultiplier = cwrap(
    "getFastForwardMultiplier",
    "number",
    [],
  );
  return getFastForwardMultiplier();
};

const logLevels = {
  1: "FATAL",
  2: "ERROR",
  4: "WARN",
  8: "INFO",
  16: "DEBUG",
  32: "STUB",
  64: "GAME ERROR",
};

const loggerStore = {
  callbackPtr: null,
};

Module.setLogger = (callback) => {
  const setLogCallback = cwrap("setLogCallback", null, ["number"]);

  if (loggerStore.callbackPtr) {
    removeFunction(loggerStore.callbackPtr);
    loggerStore.callbackPtr = null;
  }

  if (typeof callback === "function") {
    loggerStore.callbackPtr = addFunction(
      (levelValue, categoryPtr, messagePtr) => {
        const level = logLevels[levelValue] ?? "INFO";
        callback({
          level,
          category: UTF8ToString(categoryPtr),
          message: UTF8ToString(messagePtr),
        });
      },
      "viii",
    );
  }

  setLogCallback(loggerStore.callbackPtr);
};

// core callback store, used to persist long lived js function pointers for use in core callbacks in c
const coreCallbackStore = {
  alarmCallbackPtr: null,
  coreCrashedCallbackPtr: null,
  keysReadCallbackPtr: null,
  saveDataUpdatedCallbackPtr: null,
  videoFrameEndedCallbackPtr: null,
  videoFrameStartedCallbackPtr: null,
  autoSaveStateCapturedCallbackPtr: null,
  autoSaveStateLoadedCallbackPtr: null,
  gamepadConnectedCallbackPtr: null,
  gamepadDisconnectedCallbackPtr: null,
};

// adds user callbacks to the callback store, and makes function(s) available to the core in c
// passing null clears the callback, allowing for partial additions/removals of callbacks
Module.addCoreCallbacks = (callbacks) => {
  const addCoreCallbacks = cwrap("addCoreCallbacks", null, [
    "number",
    "number",
    "number",
    "number",
    "number",
    "number",
    "number",
    "number",
    "number",
    "number",
  ]);

  Object.keys(coreCallbackStore).forEach((callbackKey) => {
    const callbackName = callbackKey.replace("CallbackPtr", "Callback");
    const callback = callbacks[callbackName];

    // if the pointer is stored remove the old function pointer if a new callback was passed, or the callback is null
    if (callback !== undefined && !!coreCallbackStore[callbackKey]) {
      removeFunction(coreCallbackStore[callbackKey]);
      coreCallbackStore[callbackKey] = null;
    }

    // add the new function pointer to the store if present
    if (!!callback)
      coreCallbackStore[callbackKey] = addFunction(callback, "vi");
  });

  // add the callbacks from the store to the core
  addCoreCallbacks(
    coreCallbackStore.alarmCallbackPtr,
    coreCallbackStore.coreCrashedCallbackPtr,
    coreCallbackStore.keysReadCallbackPtr,
    coreCallbackStore.saveDataUpdatedCallbackPtr,
    coreCallbackStore.videoFrameEndedCallbackPtr,
    coreCallbackStore.videoFrameStartedCallbackPtr,
    coreCallbackStore.autoSaveStateCapturedCallbackPtr,
    coreCallbackStore.autoSaveStateLoadedCallbackPtr,
    coreCallbackStore.gamepadConnectedCallbackPtr,
    coreCallbackStore.gamepadDisconnectedCallbackPtr,
  );
};

Module.toggleRewind = (toggle) => {
  const toggleRewind = cwrap("toggleRewind", null, ["boolean"]);

  toggleRewind(toggle);
};

Module.setCoreSettings = (coreSettings) => {
  const setIntegerCoreSetting = cwrap("setIntegerCoreSetting", null, [
    "string",
    "number",
  ]);

  if (coreSettings.allowOpposingDirections !== undefined)
    setIntegerCoreSetting(
      "allowOpposingDirections",
      coreSettings.allowOpposingDirections,
    );

  if (coreSettings.gamepadInputEnabled !== undefined)
    setIntegerCoreSetting(
      "gamepadInputEnabled",
      coreSettings.gamepadInputEnabled,
    );

  if (coreSettings.rewindBufferCapacity !== undefined)
    setIntegerCoreSetting(
      "rewindBufferCapacity",
      coreSettings.rewindBufferCapacity,
    );

  if (coreSettings.rewindBufferInterval !== undefined)
    setIntegerCoreSetting(
      "rewindBufferInterval",
      coreSettings.rewindBufferInterval,
    );

  if (coreSettings?.frameSkip !== undefined)
    setIntegerCoreSetting("frameSkip", coreSettings.frameSkip);

  if (coreSettings.audioSampleRate !== undefined)
    setIntegerCoreSetting("audioSampleRate", coreSettings.audioSampleRate);

  if (coreSettings.audioBufferSize !== undefined)
    setIntegerCoreSetting("audioBufferSize", coreSettings.audioBufferSize);

  if (coreSettings.videoSync !== undefined)
    setIntegerCoreSetting("videoSync", coreSettings.videoSync);

  if (coreSettings.audioSync !== undefined)
    setIntegerCoreSetting("audioSync", coreSettings.audioSync);

  if (coreSettings.threadedVideo !== undefined)
    setIntegerCoreSetting("threadedVideo", coreSettings.threadedVideo);

  if (coreSettings.rewindEnable !== undefined)
    setIntegerCoreSetting("rewindEnable", coreSettings.rewindEnable);

  if (coreSettings.baseFpsTarget !== undefined)
    setIntegerCoreSetting("baseFpsTarget", coreSettings.baseFpsTarget);

  if (coreSettings.timestepSync !== undefined)
    setIntegerCoreSetting("timestepSync", coreSettings.timestepSync);

  if (coreSettings.showFpsCounter !== undefined)
    setIntegerCoreSetting("showFpsCounter", coreSettings.showFpsCounter);

  if (coreSettings.autoSaveStateTimerIntervalSeconds !== undefined)
    setIntegerCoreSetting(
      "autoSaveStateTimerIntervalSeconds",
      coreSettings.autoSaveStateTimerIntervalSeconds,
    );

  if (coreSettings.autoSaveStateEnable !== undefined)
    setIntegerCoreSetting(
      "autoSaveStateEnable",
      coreSettings.autoSaveStateEnable,
    );

  if (coreSettings.restoreAutoSaveStateOnLoad !== undefined)
    setIntegerCoreSetting(
      "restoreAutoSaveStateOnLoad",
      coreSettings.restoreAutoSaveStateOnLoad,
    );

  if (coreSettings.highResolutionScale !== undefined)
    setIntegerCoreSetting(
      "highResolutionScale",
      coreSettings.highResolutionScale,
    );
};

let linkLocalSession;

const linkLocalDefaultSaveName = (romPath) => {
  const split = romPath.split("/");
  const fileName = split[split.length - 1];
  const extIndex = fileName.lastIndexOf(".");
  const baseName = extIndex > -1 ? fileName.slice(0, extIndex) : fileName;
  return `/data/saves/${baseName}.sav`;
};

Module.linkLocalStartSession = ({ player1, player2 }) => {
  linkLocalSession = undefined;

  const linkLocalStartSession = cwrap("linkLocalStartSession", "boolean", [
    "string",
    "string",
    "string",
    "string",
  ]);
  const didStart = linkLocalStartSession(
    player1.romPath,
    player1.savePath ?? "",
    player2.romPath,
    player2.savePath ?? "",
  );
  if (didStart) {
    linkLocalSession = {
      player1: {
        romPath: player1.romPath,
        savePath: player1.savePath || linkLocalDefaultSaveName(player1.romPath),
      },
      player2: {
        romPath: player2.romPath,
        savePath: player2.savePath || linkLocalDefaultSaveName(player2.romPath),
      },
    };
    Module.gameName = linkLocalSession.player1.romPath;
    Module.saveName = linkLocalSession.player1.savePath;
  }
  return didStart;
};

Module.linkLocalStopSession = () => {
  const linkLocalStopSession = cwrap("linkLocalStopSession", null, []);
  linkLocalStopSession();
  linkLocalSession = undefined;
};

Module.linkLocalSetActivePlayer = (player) => {
  if (!linkLocalSession) return;

  const linkLocalSetActivePlayer = cwrap("linkLocalSetActivePlayer", null, [
    "number",
  ]);
  linkLocalSetActivePlayer(player);
  const activePlayer =
    player === 1 ? linkLocalSession.player1 : linkLocalSession.player2;
  Module.gameName = activePlayer.romPath;
  Module.saveName = activePlayer.savePath;
};

Module.linkLocalGetStatus = () => {
  const linkLocalIsRunning = cwrap("linkLocalIsRunning", "number", []);
  const linkLocalGetActivePlayer = cwrap(
    "linkLocalGetActivePlayer",
    "number",
    [],
  );

  const running = !!linkLocalIsRunning();
  const activePlayer = linkLocalGetActivePlayer();

  return {
    running,
    activePlayer: running ? activePlayer : undefined,
  };
};

Module.listShaders = () => {
  return FS.readdir("/shaders/");
};

Module.loadShader = (shaderPath) => {
  const loadShader = cwrap("loadShader", null, ["string"]);
  loadShader(shaderPath);
};

Module.unloadShader = () => {
  const unloadShader = cwrap("unloadShader", null, []);
  unloadShader();
};
