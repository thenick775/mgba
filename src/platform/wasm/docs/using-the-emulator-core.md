---
title: Using the Emulator Core
---

# Using the Emulator Core

`mGBA` is a stateful browser runtime. Create your module with a canvas, initialize its filesystem, retain the module, and drive the core through its imperative API.

```mermaid
flowchart TD
  A[Create module with a canvas] --> B[await FSInit]
  B --> C[Ready module]
  C --> D[Write content to the virtual filesystem]
  D --> E[loadGame with a ROM path]
  E --> F[Running game]

  G[Host API calls, controls, FSSync, quitGame] --> F
  F --> H[Canvas output and callbacks]
  F -. quitGame .-> C

```

## Lifecycle Rules

- Create one module per canvas and retain it for the canvas's lifetime.
- Call `FSInit()` once before loading a game or accessing persisted filesystem data.
- Use `filePaths()` when constructing filesystem paths. Upload helpers write content into the virtual filesystem, `loadGame()` receives a path in that filesystem.
- Apply settings, callbacks, logging, key bindings, and timing controls when the host needs them. They can be configured while the module is ready or while a game is running.
- Call `FSSync()` after filesystem writes when the host needs a durability guarantee. The core does not infer the host's persistence policy.
- Use `quitGame()` to end the current game while retaining the module.

## Runtime Boundaries

The core owns the emulation loop, video output, audio output, and the Emscripten virtual filesystem. The host owns the canvas element, UI state, file selection/upload, file system persistence policy, and the timing of imperative calls.
