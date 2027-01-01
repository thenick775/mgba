---
title: Threaded vs Single-Threaded
---

# Threaded vs Single-Threaded

The package provides two browser entry points. Choose one before integrating the core.

|                        | Default threaded build            | Single-threaded build                       |
| ---------------------- | --------------------------------- | ------------------------------------------- |
| Import                 | `@thenick775/mgba-wasm`           | `@thenick775/mgba-wasm/single`              |
| Cross-origin isolation | Required                          | Not required                                |
| Local link play        | Supported                         | Not supported                               |
| Threaded video         | Supported                         | Not supported                               |
| Runtime assets         | Must be same-origin with the page | Standard same-origin hosting is recommended |

## Default Multi-threaded Build

Use the default build for the full feature set, including local link play and threaded video. The page must send both headers:

```text
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

The runtime assets must be served from the same origin as the page because Emscripten starts its pthread worker from `mgba.js`.

For a no-bundler deployment, that includes all four package assets:

- `mgba.js`
- `mgba.wasm`
- `mgba.data`
- `mgba.wrapper.js`

Bundlers must emit those assets where the wrapper can load them. Use the `locateFile` module option when the asset URLs differ from the wrapper's default location.

## Single-Threaded Build

Use `/single` when the host cannot enable cross-origin isolation, such as a restrictive static host or embedding environment. Its public API is otherwise designed for the same lifecycle: create the module, call `FSInit()`, retain a reference to manipulate the core, and load games from its virtual filesystem.

Local-link and threaded-video require threads. If `emulator.version.buildVariant` is `"single-threaded"`, these options will have no effect.
