# bmf

**A Lua-first, multiplatform app framework prototype.**

Lua owns all application logic and state. RmlUi renders HTML/CSS-like markup through a small C++ host with a custom renderer. OTA updates and hot reload are first-class.

This is an early proof-of-concept: desktop builds run in GitHub Actions; Android and web are on the roadmap.

## Why this stack

| Requirement | Choice |
| --- | --- |
| Lua is the app language, with LuaJIT | LuaJIT VM embedded in the host; RmlUi's Lua plugin built against it |
| Cross-platform, Android first | RmlUi + SDL3 backend (handles text-field focus, soft keyboard/IME, touch) |
| Custom rendering engine | RmlUi emits geometry + textures; `GlRenderer` is the seed of our own renderer |
| Markup is fine alongside Lua | `.rml` + `.rcss` describe layout; `app.lua` owns behavior |
| Easy OTA / fast development | `.lua`, `.rml`, `.rcss` are plain runtime-loaded files |
| Permissive licensing | MIT (RmlUi, SDL3, LuaJIT, this repo) |

egui was ruled out because Android IME support is still unresolved. Slint was ruled out because of GPL-3.0 licensing. Makepad is the fallback if a fully Rust host becomes a requirement.

## Layout

```
assets/                  OTA-able app: boot.lua, app.lua, app.rml, app.rcss
src/main.cpp             entry point + --smoke flag
src/host.cpp/.hpp        SDL3 window, input, LuaJIT VM, RmlUi bootstrap, OTA, watcher
src/renderer.cpp/.hpp    custom RmlUi RenderInterface (OpenGL)
tools/package_bundle.py  builds a versioned OTA bundle
.github/workflows/       desktop CI (Linux + macOS)
```

## How it works

1. The host creates an SDL3 window + GL context, installs its system/file/render interfaces, and initialises RmlUi.
2. It creates a LuaJIT state and calls `Rml::Lua::Initialise(lua_)`.
3. `assets/boot.lua` is loaded once. It defines `bmf_on_reload` and persists state in `_G.bmf_state`.
4. `assets/app.lua` creates the RmlUi context, loads `app.rml`, wires event handlers, and syncs from Lua state.
5. Each frame the host forwards SDL input to the RmlUi context, then calls `Update()` and `Render()`.
6. Saving any watched asset triggers a Lua reload **without losing `_G.bmf_state`**.

Lua API exposed by the host:

```lua
bmf.version        -- framework version
bmf.width, bmf.height
bmf.font_path
bmf.asset_dir
bmf.entry          -- path of the active app.lua
bmf.reload()       -- force reload
bmf.install_bundle(path)  -- install an OTA bundle directory
```

## Building

All heavy builds happen in GitHub Actions. Locally, if you have the deps:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/bmf
```

Required deps: SDL3, LuaJIT, FreeType, itlib, robin-hood-hashing. RmlUi 6.3 is fetched by CMake.

CI bootstraps vcpkg, installs those deps, builds on Linux and macOS, and runs a 30-frame smoke test under Xvfb.

## OTA bundles

```sh
python3 tools/package_bundle.py 1.0.0
# produces build/bundles/1.0.0/ with manifest.json + app files
```

At runtime:

```lua
bmf.install_bundle("build/bundles/1.0.0")
```

The host validates `manifest.json`, switches its file interface to the bundle directory, and reloads the app while preserving Lua state. The previous bundle stays on disk for rollback.

Current status: directory-based bundles with SHA-256 digests. Signatures, atomic swap, download/update checks and rollback UI are roadmap items.

## Roadmap

- [ ] Android build via NDK/Gradle; verify SDL3 soft keyboard end-to-end
- [ ] Web build via Emscripten
- [ ] Image loading in `GlRenderer`; CSS transforms and clip masks
- [ ] Signed bundles, atomic install, rollback
- [ ] Lua API for networking, timers, storage and native dialogs
- [ ] Sandboxing OTA scripts
- [ ] Replace the OpenGL seed renderer with the production engine

## License

MIT
