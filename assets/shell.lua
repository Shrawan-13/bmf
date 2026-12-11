-- shell.lua — framework shell. Loaded by boot.lua on every (re)load.
--
-- Owns the "shell" RmlUi context (rendered on top of the project app):
--   * Launcher: connection options (USB / QR / manual URL), shown at start.
--     When a dev-server connection comes up, the project app opens itself.
--   * Debug overlay: connection/version diagnostics + actions, toggled by
--     shaking the phone (host sets the flag; see bmf_shell_toggle_debug).
--
-- The project app (bmf.entry, e.g. app.lua) lives in the "main" context and
-- is loaded by open_app() below. User state lives in bmf_state, which
-- survives reloads; shell UI state is kept in bmf_state.shell.

local state = bmf_state
local shell_state = state.shell or {}
state.shell = shell_state
shell_state.mode = shell_state.mode or "launcher"       -- "launcher" | "app"
shell_state.debug = shell_state.debug or false
shell_state.auto_open = true                             -- open app on connect
if not shell_state.url_input or shell_state.url_input == "" then
  shell_state.url_input = (bmf.dev_url and bmf.dev_url ~= "")
      and bmf.dev_url or "http://127.0.0.1:8787/"
end

local ctx = rmlui.contexts["shell"]
if not ctx then
  if not bmf.create_context("shell", bmf.width, bmf.height) then
    error("could not create shell context")
  end
  ctx = rmlui.contexts["shell"]
end

if not state.font_loaded then
  bmf.load_font(bmf.font_path)
  state.font_loaded = true
end

-- Fresh documents on every execution; handler closures point at locals below.
ctx:UnloadAllDocuments()
local launcher_doc = nil
local debug_doc = nil

-- The RmlUi Lua binding does not reliably expose <input>.value as a Lua
-- property (reads back nil on device), so go through the "value" attribute,
-- which is what the input element renders from.
local function input_value(el)
  if not el then return "" end
  local v = nil
  if el.GetAttribute then
    local ok, attr = pcall(el.GetAttribute, el, "value")
    if ok then v = attr end
  end
  if v == nil then v = el.value end
  return v or ""
end

local function set_input_value(el, text)
  if not el then return end
  el.value = text
  if el.SetAttribute then
    local ok, err = pcall(el.SetAttribute, el, "value", text)
    if not ok then print("[bmf-shell] SetAttribute(value) failed: " .. tostring(err)) end
  end
end

local function set_text(doc, id, text)
  if not doc then return end
  local el = doc:GetElementById(id)
  if el then el.inner_rml = tostring(text) end
end

local function status_text(st)
  if st.connected then
    return "Connected (v" .. tostring(st.active_version or 0) .. ")", true
  elseif st.state == "connecting" then
    return "Connecting...", false
  elseif st.state == "error" then
    return "Connection error", false
  end
  return "Not connected", false
end

-- NOTE: the RmlUi Lua binding does not expose ElementDocument:IsVisible(),
-- so visibility is tracked via mode/debug flags (set wherever Show/Hide is
-- called) instead of querying the document.
local function sync_launcher()
  if not launcher_doc or shell_state.mode ~= "launcher" then return end
  local st = bmf.dev_status()
  local text, ok = status_text(st)
  local el = launcher_doc:GetElementById("status")
  if el then
    el.inner_rml = text
    el.style["color"] = ok and "#4ade80" or "#fbbf24"
  end
  set_text(launcher_doc, "url", st.url ~= "" and st.url or "(no server URL)")
  set_text(launcher_doc, "error", st.error or "")
end

local function sync_debug()
  if not debug_doc or not shell_state.debug then return end
  local st = bmf.dev_status()
  set_text(debug_doc, "dbg_state", st.state)
  set_text(debug_doc, "dbg_url", st.url ~= "" and st.url or "(none)")
  set_text(debug_doc, "dbg_version", st.version or 0)
  set_text(debug_doc, "dbg_active", st.active_version or 0)
  set_text(debug_doc, "dbg_files", st.files or 0)
  local entry = tostring(bmf.entry or "")
  local rel = entry:match("bmf_dev/active/(.*)$")
  set_text(debug_doc, "dbg_entry", rel and ("active/" .. rel) or entry)
  set_text(debug_doc, "dbg_error", st.error or "")
end

local show_launcher, open_app, toggle_debug

local function load_debug()
  if debug_doc then return end
  debug_doc = ctx:LoadDocument("debug.rml")
  if not debug_doc then
    print("[bmf-shell] could not load debug.rml")
    return
  end
  debug_doc:Show()
  debug_doc:GetElementById("dbg_close"):AddEventListener("click", function()
    toggle_debug()
  end)
  debug_doc:GetElementById("dbg_reconnect"):AddEventListener("click", function()
    local st = bmf.dev_status()
    bmf.dev_connect(st.url ~= "" and st.url or shell_state.url_input)
  end)
  debug_doc:GetElementById("dbg_disconnect"):AddEventListener("click", function()
    bmf.dev_disconnect()
  end)
  debug_doc:GetElementById("dbg_reload"):AddEventListener("click", function()
    print("[bmf-shell] manual reload")
    bmf.reload()
  end)
  debug_doc:GetElementById("dbg_launcher"):AddEventListener("click", function()
    shell_state.debug = false
    show_launcher(true)
  end)
  debug_doc:GetElementById("dbg_clear"):AddEventListener("click", function()
    print("[bmf-shell] clearing dev files")
    bmf.dev_clear()
  end)
  sync_debug()
end

toggle_debug = function()
  shell_state.debug = not shell_state.debug
  print("[bmf-shell] debug=" .. tostring(shell_state.debug))
  if shell_state.debug then
    load_debug()
    if debug_doc then debug_doc:Show() end
  elseif debug_doc then
    debug_doc:Hide()
  end
end

show_launcher = function(manual)
  shell_state.mode = "launcher"
  if manual then shell_state.auto_open = false end
  if debug_doc and not shell_state.debug then debug_doc:Hide() end
  if not launcher_doc then
    launcher_doc = ctx:LoadDocument("launcher.rml")
    if not launcher_doc then
      print("[bmf-shell] could not load launcher.rml")
      return
    end
    launcher_doc:Show()
    local input = launcher_doc:GetElementById("urlinput")
    if input then
      set_input_value(input, shell_state.url_input)
      print("[bmf-shell] urlinput='" .. tostring(input_value(input)) .. "'")
      input:AddEventListener("change", function()
        shell_state.url_input = input_value(input)
      end)
    end
    launcher_doc:GetElementById("btn_usb"):AddEventListener("click", function()
      shell_state.url_input = "http://127.0.0.1:8787/"
      set_input_value(launcher_doc:GetElementById("urlinput"),
                      shell_state.url_input)
      print("[bmf-shell] connecting via USB -> " .. shell_state.url_input)
      bmf.dev_connect(shell_state.url_input)
    end)
    launcher_doc:GetElementById("btn_connect"):AddEventListener("click", function()
      local el = launcher_doc:GetElementById("urlinput")
      if el then shell_state.url_input = input_value(el) end
      print("[bmf-shell] connecting -> " .. tostring(shell_state.url_input))
      bmf.dev_connect(shell_state.url_input)
    end)
    launcher_doc:GetElementById("btn_qr"):AddEventListener("click", function()
      if bmf.scan_qr then bmf.scan_qr() end
    end)
    launcher_doc:GetElementById("btn_disconnect"):AddEventListener("click", function()
      bmf.dev_disconnect()
    end)
    launcher_doc:GetElementById("btn_open"):AddEventListener("click", function()
      shell_state.auto_open = true
      open_app()
    end)
  else
    launcher_doc:Show()
  end
  sync_launcher()
end

open_app = function()
  shell_state.mode = "app"
  if launcher_doc then launcher_doc:Hide() end
  local chunk, err = bmf.load_file(bmf.entry)
  if not chunk then
    print("[bmf-shell] app load failed: " .. tostring(err))
    shell_state.mode = "launcher"
    show_launcher(true)
    set_text(launcher_doc, "error", "App load failed: " .. tostring(err))
    return
  end
  local ok, run_err = pcall(chunk)
  if not ok then
    print("[bmf-shell] app run failed: " .. tostring(run_err))
    shell_state.mode = "launcher"
    show_launcher(true)
    set_text(launcher_doc, "error", "App error: " .. tostring(run_err))
    return
  end
  print("[bmf-shell] app opened from " .. bmf.entry)
  if shell_state.debug then
    load_debug()
    if debug_doc then debug_doc:Show() end
  end
end

bmf_shell_toggle_debug = toggle_debug

-- Called by the host once per second. Project apps may define the global
-- bmf_app_tick() to get their own per-second callback (timers, playback
-- progress, polling) without touching shell internals.
bmf_on_tick = function()
  sync_launcher()
  sync_debug()
  if _G.bmf_app_tick then
    local ok, tick_err = pcall(_G.bmf_app_tick)
    if not ok then
      print("[bmf-shell] bmf_app_tick failed: " .. tostring(tick_err))
    end
  end
  if shell_state.mode == "launcher" and shell_state.auto_open then
    local st = bmf.dev_status()
    if st.connected then
      print("[bmf-shell] dev server connected; opening app")
      open_app()
    end
  end
end

-- Initial screen for this load.
if shell_state.mode == "app" then
  open_app()
else
  show_launcher(false)
end
if shell_state.debug then
  load_debug()
  if debug_doc then debug_doc:Show() end
end
