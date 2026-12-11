# Tooling design: CLI, dev server, hot reload, Kotlin bridge

This design follows the patterns that work in Expo (native dev build installed
once, dev server serves the script), Flutter (hot reload injects new code into
a live runtime and preserves state), and ZXing Android Embedded (`ScanContract`
for QR scanning).

## 1. Project structure (`bmf new`)

```
myapp/
  bmf.toml            # metadata, dev.port, dev.url
  app/
    main.lua          # logic + state (hot reloadable)
    ui.rml            # markup (hot reloadable)
    ui.rcss           # styles (hot reloadable)
  native/kotlin/      # compiled into binary (rebuild required)
  assets/             # fonts, images
```

Lua owns all app state in `_G.bmf_state`. Reloading script code preserves it,
the same way Flutter preserves widget state across hot reload.

## 2. Dev server (`bmf dev`)

A small HTTP server watches `app/` and `assets/`, hashes every file and bumps
a version on change. Protocol (deliberately line-based):

```
GET /api/manifest?since=<v>&wait=25
VERSION 12
FILE main.lua 9f... 1024
FILE ui.rml   ca... 512

GET /api/file/main.lua  -> raw bytes
GET /api/status         -> JSON summary
GET /health             -> "bmf-dev ok"
```

Sync runs on a **background native thread** (`DevClient` in `src/dev_client.*`),
never on the render/Lua thread. It keeps a persistent long-poll connection
open: the server holds `/api/manifest` for up to 25s and answers immediately
when files change, so a save on the PC reloads on the device in well under a
second and an idle connection costs one request per 25s. Downloads are
SHA-256 verified, written to a `.tmp` file and atomically renamed into
`<filesDir>/bmf_dev/active/`; the render thread then runs the same reload
path used by OTA updates. Failures back off exponentially (0.5s → 5s) and
retry forever; after any failed round the next successful response forces a
full manifest walk, so a restarted dev server (whose version counter resets)
can never leave stale files behind. Lua observes it all through
`bmf.dev_status()` / `bmf.dev_connect(url)` / `bmf.dev_disconnect()` /
`bmf.dev_clear()` — all non-blocking.

### Framework shell: launcher + shake debug

The binary ships a built-in shell (`shell.lua`, `launcher.*`, `debug.*` in the
host assets) that owns a separate "shell" RmlUi context rendered on top of the
project's "main" context:

- Boot shows the **launcher**: connection options (USB default URL, QR scan,
  manual URL) plus "Open App". When a connection comes up, the project app
  opens automatically.
- **Shaking the phone** (accelerometer; F2 on desktop) toggles a debug
  overlay: connection state, URL, server/active versions, synced file count,
  entry script, and actions (reconnect, disconnect, reload, show launcher,
  clear dev files).
- Shell files are **never overwritten by dev sync** (client denylist +
  file-interface forces built-in assets), so a broken project update cannot
  brick the launcher. If the project app fails to load, the shell falls back
  to the launcher and shows the error.

### Connectivity

- **LAN / hotspot** — server binds `0.0.0.0`; QR encodes
  `http://<lan-ip>:8787/`. This works when the phone gives the PC a hotspot:
  the PC's LAN address is reachable from the phone.
- **USB debugging** — `bmf dev --usb` runs `adb reverse tcp:8787 tcp:8787`
  (checked per device), optionally launches the app (`--package`) and
  broadcasts the dev URL to it; the launcher's **Connect USB** button targets
  `http://127.0.0.1:8787/` directly. This is the recommended path: loopback
  over USB is fast and independent of WiFi/hotspot state.
- **Manual** — `dev.url` in `bmf.toml`, or scan a QR inside the app.

The CLI is a single Go binary (`cli/`, embedded project template, no runtime
dependencies): `bmf new` scaffolds a project (validating the app name/id,
substituting `bmf.toml` and titles), `bmf dev` runs the server above, and
`bmf devices` lists adb devices. QR codes are rendered in-terminal by the
pure-Go `skip2/go-qrcode`. In-app scanning uses
`com.journeyapps:zxing-android-embedded:4.3.0`.

## 3. Hot reload rules

- Lua, RML, RCSS, assets → hot reload, state preserved.
- Kotlin/Java/C++ → full rebuild (native code cannot be injected).

Errors in reloaded Lua are reported in the in-app log overlay; the previous
good state stays live.

## 4. Kotlin bridge

A single JNI entry point keeps the bridge small:

```kotlin
object BmfKotlin {
    @JvmStatic fun dispatch(name: String, argsJson: String): String
}
```

The C++ host exposes `bmf.kotlin(name, argsTable)` to Lua. Arguments and
return values are JSON-encoded strings. Kotlin methods are discovered from
`native/kotlin/` at build time and generated into a small registry class.
Because the bridge uses one JNI call regardless of how many Kotlin modules
exist, adding a module costs no native code changes beyond a rebuild.

## 5. OTA vs dev

Both use the same "bundle manifest + file fetch + reload" pipeline:

- dev bundle: served locally by `bmf dev`, unsigned, fast iteration
- OTA bundle: signed zip downloaded from your server, verified before install

The app logic does not care which one delivered the files.
