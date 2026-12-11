# __APP_NAME__

A bmf app — Lua logic, RmlUi markup (`ui.rml`/`ui.rcss`), C++/Kotlin only where
Lua cannot go.

```
bmf.toml          app metadata + dev server settings
app/main.lua      all logic and state (hot reloadable)
app/ui.rml        markup
app/ui.rcss       styles
native/kotlin/    Kotlin modules callable from Lua via bmf.kotlin()
```

## Develop

```bash
bmf dev --app app            # LAN / device hotspot
bmf dev --app app --usb      # USB debugging (adb reverse) — recommended
```

On the phone, the bmf launcher offers **Connect USB**, QR scan, and manual
URL. Once connected, the app opens automatically and every save under `app/`
reloads instantly with `bmf_state` preserved. **Shake the phone** for the
debug overlay (connection state, versions, actions).

Kotlin changes require a native rebuild; Lua/RML/RCSS do not.
