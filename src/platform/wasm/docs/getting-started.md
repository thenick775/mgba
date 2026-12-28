---
title: Getting Started
---

# Getting Started

Install the package, choose a build, create a module for your canvas, and initialize its filesystem before loading roms/saves/cheats/patches/etc.

## Install

```bash
npm install @thenick775/mgba-wasm
```

## Choose a Build

Use the default entry point when the host can provide cross-origin isolation and needs all core features:

```ts
import mGBA from "@thenick775/mgba-wasm";
```

Use the single-threaded entry point when cross-origin isolation is not available:

```ts
import mGBA from "@thenick775/mgba-wasm/single";
```

See [Threaded vs Single-Threaded](./threaded-vs-single-threaded.md) for the feature and deployment requirements of each build.

## Initialize

Create the module after the canvas is available. The same function works in React, vanilla JavaScript, or another framework.

```ts
import mGBA from "@thenick775/mgba-wasm";

// create the emulator core
const emulator = await mGBA({ canvas });
// initialize its file system
await emulator.FSInit();
```

Retain the returned module your application state and drive it from UI event handlers. `FSInit()` must finish before reading files, writing files, or loading a game.

For a setup with no bundler, run `npm pack @thenick775/mgba-wasm` and serve `mgba.js`, `mgba.wasm`, `mgba.data`, and `mgba.wrapper.js` with the page, then import `./mgba.wrapper.js` from a module script.

## Load a ROM

Place a ROM in the virtual filesystem, then pass its virtual path to `loadGame()`.

```ts
import type { mGBAEmulator } from "@thenick775/mgba-wasm";

async function loadRom(emulator: mGBAEmulator, file: File) {
  await new Promise<void>((resolve) => {
    emulator.uploadRom(file, resolve);
  });

  const romPath = `${emulator.filePaths().gamePath}/${file.name}`;

  if (!emulator.loadGame(romPath)) {
    throw new Error(`Could not load ${file.name}`);
  }
}
```

See [Using the Emulator Core](./using-the-emulator-core.md) for the full emulator lifecycle.

See the [complete mGBAEmulator method reference](http://localhost:8080/interfaces/mgba.mGBAEmulator.html#methods) for all available methods and types.
