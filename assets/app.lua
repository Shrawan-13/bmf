-- app.lua is the OTA-updateable application. All logic and state is Lua.

local state = bmf_state
state.count = state.count or 0
state.name = state.name or "world"

-- Create the UI shell once; reloads only swap the document.
local ctx = rmlui.contexts["main"]
print("[bmf] ctx lookup=" .. tostring(ctx) .. " dims=" .. tostring(bmf.width) .. "x" .. tostring(bmf.height))
if not ctx then
  local dims = Vector2i.new(bmf.width, bmf.height)
  print("[bmf] dims obj=" .. tostring(dims))
  ctx = rmlui.CreateContext("main", dims)
  print("[bmf] CreateContext returned " .. tostring(ctx))
  print("[bmf] LoadFontFace=" .. tostring(rmlui.LoadFontFace(bmf.font_path)))
end

ctx:UnloadAllDocuments()
local doc = ctx:LoadDocument("app.rml")
if not doc then error("could not load app.rml") end
doc:Show()

local function sync()
  doc:GetElementById("count").inner_rml = tostring(state.count)
  doc:GetElementById("greet").inner_rml = "Hello, " .. state.name .. "!"
  doc:GetElementById("source").inner_rml = bmf.entry
end

doc:GetElementById("inc"):AddEventListener("click", function()
  state.count = state.count + 1
  sync()
end)

doc:GetElementById("reset"):AddEventListener("click", function()
  state.count = 0
  sync()
end)

local name_input = doc:GetElementById("name")
name_input:AddEventListener("change", function()
  state.name = name_input.value ~= "" and name_input.value or "world"
  sync()
  print("[bmf] name=" .. state.name)
end)

sync()

-- On Android, focus the text field at startup so the soft keyboard / IME path
-- is exercised (and verifiable in CI via logcat).
if bmf.is_android then name_input:Focus() end
