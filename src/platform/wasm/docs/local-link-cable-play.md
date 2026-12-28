---
title: Local Link Cable Play
---

# Local Link Cable Play

Local link cable play runs two ROMs inside one emulator module and connects them through mGBA's local link cable implementation. It is available only from the default threaded package entry point, `@thenick775/mgba-wasm/single` does not support local link play.

```mermaid
flowchart TD
  A[Create module and initialize filesystem] --> B[Prepare two ROM paths, and optional save paths]
  B --> C[linkLocalStartSession with player1 and player2]
  C -->|true| D[Two-player session running]
  C -->|false| E[Local link cable failed]

  D --> F[linkLocalSetActivePlayer with 1 or 2]
  F --> G[Normal input APIs control the active player]
  G --> H[Canvas renders the active player]
  H --> D

  D --> I[linkLocalGetStatus]
  I --> J[Read running state and active player]
  J --> D

  D --> K[linkLocalStopSession]
  K --> L[Link cable and both running games are torn down]
```

## Start a Session

Call `linkLocalStartSession()` after `FSInit()` and after both ROM files have been placed in the virtual filesystem. Each player requires a ROM path and can use a separate save path.

```ts
const paths = emulator.filePaths();

const started = emulator.linkLocalStartSession({
  player1: {
    romPath: `${paths.gamePath}/player-one.gba`,
    savePath: `${paths.savePath}/player-one.sav`,
  },
  player2: {
    romPath: `${paths.gamePath}/player-two.gba`,
    savePath: `${paths.savePath}/player-two.sav`,
  },
});
```

## Active Player

The module has one canvas and the usual set of normal input APIs. Set the player shown on the canvas and controlled by `buttonPress()`, `buttonUnpress()`, keyboard input, and other related controls:

```ts
emulator.linkLocalSetActivePlayer(1);
emulator.buttonPress("A");
emulator.buttonUnpress("A");
```

Use `linkLocalGetStatus()` to read whether a session is running and which player is active.

## Stop a Session

Call `linkLocalStopSession()` to stop the link cable session. It tears down the local link cable and both games started by the session.

## Requirements

- Use the default `@thenick775/mgba-wasm` threaded entry point.
- Serve the threaded build+assets with cross-origin isolation.
