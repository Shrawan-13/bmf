-- boot.lua is loaded once by the C++ host. It survives all app reloads.
-- State lives in _G.bmf_state so OTA updates never lose user data.

bmf_state = bmf_state or {}

local function reload()
  local ok, err = pcall(dofile, bmf.entry)
  if not ok then
    print("[bmf] app reload failed: " .. tostring(err))
  else
    print("[bmf] app loaded from " .. bmf.entry)
  end
end

-- The host calls this on file changes and OTA bundle installs.
bmf_on_reload = reload

reload()
