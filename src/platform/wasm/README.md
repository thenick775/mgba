# mGBA-wasm

A stateful, browser-first Game Boy and Game Boy Advance emulator core built on mGBA and compiled to WebAssembly.

Built from my [fork of mGBA](https://github.com/thenick775/mgba/tree/feature/wasm), this core is distributed as an npm package with a typed, framework-agnostic API, designed for easy integration into modern frontend frameworks and vanilla JavaScript applications alike.

See the [API documentation](https://thenick775.github.io/mgba/) for an in-depth look at the core and its capabilities.

This core currently powers [gbajs3](https://gba.nicholas-vancise.dev)!

## Install

```bash
npm i @thenick775/mgba-wasm
```

## React

To instantiate the emulator using react:

```
import mGBA, { type mGBAEmulator } from '@thenick775/mgba-wasm';
import { useEffect, useState } from 'react';

export const useEmulator = (canvas: HTMLCanvasElement | null) => {
  const [emulator, setEmulator] = useState<mGBAEmulator | null>(null);

  useEffect(() => {
    const initialize = async () => {
      if (canvas) {
        const Module = await mGBA({ canvas });

        const mGBAVersion =
          Module.version.projectName + ' ' + Module.version.projectVersion;
        console.log(mGBAVersion);

        await Module.FSInit();

        setEmulator(Module);
      }
    };

    initialize();
  }, [canvas]);

  return emulator;
};
```

## Vanilla

In a vanilla javascript project with no bundler, first download the published package tarball:

```bash
npm pack @thenick775/mgba-wasm
```

Extract these files from `package/dist/` and serve them from the same origin as your page:

- `mgba.js`
- `mgba.wasm`
- `mgba.data`
- `mgba.wrapper.js`

Then instantiate the emulator as follows:

```html
<canvas id="canvas" width="240" height="160"></canvas>

<script type="module">
  import mGBA from "./mgba.wrapper.js";

  const canvas = document.getElementById("canvas");
  const Module = await mGBA({ canvas });
  await Module.FSInit();

  console.log(
    `version ${Module.version.projectName + " " + Module.version.projectVersion}`,
  );
</script>
```

For the interactive vanilla demo, see the [Bundled Demo](https://github.com/thenick775/mgba/blob/feature/wasm/README.md#bundled-demo) readme section.

## Cross-origin Isolation

The default exported build uses threads, the page serving it must enable cross-origin isolation:

```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

All four files must be same-origin with the page because the threaded runtime starts its pthread worker from `mgba.js`.

## Running without threads/cross-origin isolation

Use `@thenick775/mgba-wasm/single` when importing to run the core without requiring cross-origin isolation.

This alternative single threaded build entrypoint does not support local GBA link or threaded video.

## API

The core exposes the following contract in addition to some standard Emscripten `Module` utilities such as `Module.FS`. This is a stateful emulator runtime designed to be created once, retained by the host application, and driven through the imperative API below.

Lifecycle:

- `FSInit()`
- `FSSync()`
- `pauseGame()`
- `resumeGame()`
- `pauseAudio()`
- `resumeAudio()`
- `quickReload()`
- `quitGame()`
- `quitMgba()`

ROM and file management:

- `loadGame(romPath, savePathOverride)`
- `listRoms()`
- `listSaves()`
- `filePaths()`
- `uploadRom(file, callback)`
- `uploadSaveOrSaveState(file, callback)`
- `uploadCheats(file, callback)`
- `uploadPatch(file, callback)`
- `uploadScreenshot(file, callback)`
- `uploadAutoSaveState(autoSaveStateName, data)`

Input management:

- `buttonPress(name)`
- `buttonUnpress(name)`
- `toggleInput(enabled)`
- `getGamepadStatus()`
- `bindKey(bindingName, inputName)`
- `bindGamepad(bindingName, inputName)`
- `getDefaultKeyBindings()`
- `getDefaultGamepadBindings()`
- `getGamepadBindingName(bindingName)`
- `resetKeyBindings()`
- `resetGamepadBindings()`

Save data and save states:

- `getSave()`
- `saveState(slot)`
- `loadState(slot)`
- `saveStateSlot(slot, flags)`
- `loadStateSlot(slot, flags)`
- `forceAutoSaveState()`
- `loadAutoSaveState()`
- `getAutoSaveState()`

Audio, timing, and speed:

- `getVolume()`
- `setVolume(percent)`
- `getMainLoopTimingMode()`
- `getMainLoopTimingValue()`
- `setMainLoopTiming(mode, value)`
- `getFastForwardMultiplier()`
- `setFastForwardMultiplier(multiplier)`
- `screenshot(fileName)`

Callbacks and core settings:

- `addCoreCallbacks(coreCallbacks)`
- `autoLoadCheats()`
- `setLogger(callback)`
- `setCoreSettings(coreSettings)`
- `toggleRewind(toggle)`

Local link cable play:

- `linkLocalStartSession(options)`
- `linkLocalStopSession()`
- `linkLocalSetActivePlayer(player)`
- `linkLocalGetStatus()`

Video shaders:

- `listShaders()`
- `loadShader(shaderPath)`
- `unloadShader()`

See `dist/mgba.d.ts` for full signatures and inline documentation.

## Source

See the repo [README](https://github.com/thenick775/mgba/tree/feature/wasm#readme) for further details such as:

- building from source
- running the bundled demo
- repository and implementation details
