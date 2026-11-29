# __APP_NAME__

A bmf app.

```
bmf.toml          app metadata + dev server settings
app/main.lua      all logic and state
app/ui.rml        markup
app/ui.rcss       styles
native/kotlin/    Kotlin modules callable from Lua
```

## Develop

```bash
bmf dev --app app          # LAN / hotspot
bmf dev --app app --usb    # USB debugging (adb reverse)
```

Scan the QR code from the app's dev-connect screen, or set `dev.url` in
`bmf.toml`. Save any file under `app/` and the app reloads instantly while
keeping `bmf_state`.

Kotlin changes require a native rebuild; Lua/RML/RCSS do not.
