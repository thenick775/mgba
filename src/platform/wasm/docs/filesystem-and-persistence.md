---
title: Filesystem and Persistence
---

# Filesystem and Persistence

The core uses an Emscripten virtual filesystem backed by IDBFS (IndexedDB). The host imports/exports content to/from that filesystem and decides when changes must be persisted.

```mermaid
flowchart LR
  A[Host File or bytes] --> B[Upload helper or module.FS]
  B --> C[Virtual filesystem]
  C --> D[ROM, save, state, cheats, patch, shader, or screenshot]
  D --> E[Running core]
  E --> F[Save data, state, or screenshot write]
  F --> C
  C --> G[await FSSync to persist the filesystem to disk]
  G --> H[IDBFS persistent storage]
```

## Initialize Before Access

Call `await FSInit()` once before reading files, writing files, listing content, or loading a game. It creates the runtime directories and loads persisted IDBFS content.

Use `filePaths()` instead of hard-coding filesystem locations:

```ts
const paths = emulator.filePaths();

console.log(paths.gamePath);
console.log(paths.savePath);
console.log(paths.saveStatePath);
console.log(paths.autosave);
```

## Import Content

Use the upload methods for browser `File` objects:

- `uploadRom()` for games
- `uploadSaveOrSaveState()` for battery saves and manual save states
- `uploadAutoSaveState()` for autosave bytes
- `uploadCheats()` and `uploadPatch()` for game-specific content
- `uploadScreenshot()` for imported screenshots

After a ROM upload completes, its virtual path is `${filePaths().gamePath}/${file.name}`. Pass that path to `loadGame()`.

## Persist to Disk

`FSSync()` copies filesystem changes to the persistent IDBFS backing store. Await it whenever the host requires a durability guarantee, such as a save checkpoint, after importing a file, or before taking an action like closing the app.

```ts
if (emulator.saveState(1)) {
  await emulator.FSSync();
}
```

The core cannot know which writes are important for the host to send to disk. A host may synchronize after every relevant write, specific user interactions, batch synchronization, or use callbacks to decide when to call `FSSync()`.

## Read and Export

Use `getSave()` for the current game's battery save data, `getAutoSaveState()` for the current autosave, and `module.FS` for direct file reads when needed. The host owns download/export UI and any cloud synchronization policy.
