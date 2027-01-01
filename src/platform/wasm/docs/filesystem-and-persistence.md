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

Call `await FSInit()` once before reading files, writing files, listing content, or loading a game. It creates the runtime directories and loads persisted IDBFS content from disk.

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

- `uploadRom()` and `uploadPatch()` for games and soft patching
- `uploadSaveOrSaveState()` for battery saves and manual save states
- `uploadAutoSaveState()` for autosave states
- `uploadCheats()` for libretro formatted cheat files
- `uploadScreenshot()` to import screenshots

Files are associated with a ROM by its filename without the extension. For example, `inclement_emerald.gba` uses the following names:

- `inclement_emerald.sav` for the battery save, loaded when the game starts unless `loadGame()` is given a save path override.
- `inclement_emerald.cheats` and `inclement_emerald.(bps|ups|ips)` for cheats and patches, checked when the game starts.
- `inclement_emerald_auto.ss` for the autosave state. The core attempts to restore it after loading the game when `restoreAutoSaveStateOnLoad` is enabled, which is the default. `autoSaveStateEnable` separately controls periodic autosave capture.
- `inclement_emerald.ssN` for manual save state slot `N`, such as `.ss1` or `.ss42`. Use as many numbered slots as storage allows, load them with `loadState(N)`.

Complete uploads of saves, cheats, patches, and autosave states before starting the game if they should be picked up at startup.

Upload the ROM first, then load it from the upload completion callback:

```ts
emulator.uploadRom(file, () => {
  const romPath = `${emulator.filePaths().gamePath}/${file.name}`;

  const success = emulator.loadGame(romPath);
  if (success) console.log("rom started successfully");
});
```

## Persist to Disk

`FSSync()` copies filesystem changes to the persistent IDBFS backing store. Await it whenever the host requires a durability guarantee, such as a save checkpoint, after importing a file, periodically, or before taking an action like closing the app. The `/data` mount requires an explicit sync, while `/autosave` persists automatically.

```ts
if (emulator.saveState(1)) {
  await emulator.FSSync();
}
```

The core cannot know which writes are important for the host to send to disk. A host may synchronize after every relevant write, specific user interactions, batch synchronization, or use callbacks to decide when to call `FSSync()`.

## Read and Export

Use `getSave()` for the current game's battery save data, `getAutoSaveState()` for the current autosave, and `module.FS` for direct file reads when needed. The host owns download/export UI and any cloud synchronization policy.
