-- app.lua is the OTA-updateable application. All logic and state is Lua.

local state = bmf_state
state.count = state.count or 0
state.name = state.name or "world"

-- Create the UI shell once; reloads only swap the document.
local ctx = rmlui.contexts["main"]
if not ctx then
  if not bmf.create_context("main", bmf.width, bmf.height) then
    error("could not create RmlUi context")
  end
  bmf.load_font(bmf.font_path)
  ctx = rmlui.contexts["main"]
end

ctx:UnloadAllDocuments()
local doc = ctx:LoadDocument("app.rml")
if not doc then error("could not load app.rml") end
doc:Show()
print("[bmf] document loaded")

local function sync()
  doc:GetElementById("count").inner_rml = tostring(state.count)
  doc:GetElementById("greet").inner_rml = "Hello, " .. state.name .. "!"
  doc:GetElementById("source").inner_rml = bmf.entry
end

local inc_button = doc:GetElementById("inc")
print("[bmf] inc at " .. tostring(inc_button.offset_left) .. "," ..
      tostring(inc_button.offset_top) .. " size " ..
      tostring(inc_button.offset_width) .. "x" ..
      tostring(inc_button.offset_height))
inc_button:AddEventListener("click", function()
  state.count = state.count + 1
  print("[bmf] click count=" .. tostring(state.count))
  sync()
end)

doc:GetElementById("reset"):AddEventListener("click", function()
  state.count = 0
  sync()
end)

local name_input = doc:GetElementById("name")
local function input_value(el)
  -- <input>.value is not exposed as a Lua property on device; use attribute.
  if el.GetAttribute then
    local ok, v = pcall(el.GetAttribute, el, "value")
    if ok and v ~= nil then return v end
  end
  return el.value or ""
end
name_input:AddEventListener("change", function()
  local v = input_value(name_input)
  state.name = v ~= "" and v or "world"
  sync()
  print("[bmf] name=" .. state.name)
end)

doc:GetElementById("shell").style["padding-top"] =
  tostring(bmf.safe_top or 0) .. "dp"

doc:GetElementById("devscan"):AddEventListener("click", function()
  if bmf.scan_qr then bmf.scan_qr() end
end)

-- Kotlin bridge demo: bmf.kotlin(name, argsJson) -> resultJson.
local kotlin_button = doc:GetElementById("kotlin")
if kotlin_button then
  kotlin_button:AddEventListener("click", function()
    local args = '{"name":"' .. state.name .. '"}'
    local out = bmf.kotlin("example.greet", args)
    print("[bmf] kotlin example.greet -> " .. out)
    local msg = out:match('"result"%s*:%s*"(.-)"')
    if msg then
      doc:GetElementById("greet").inner_rml = msg
    else
      doc:GetElementById("greet").inner_rml = out
    end
  end)
end

sync()

-- NOTE: dev-server sync is handled by the host's background DevClient (see
-- bmf.dev_status()). bmf_on_tick is owned by the framework shell and must
-- not be overridden by project apps.


