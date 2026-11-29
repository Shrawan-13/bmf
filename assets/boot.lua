-- boot.lua is loaded once by the C++ host. It survives all app reloads.
-- State lives in _G.bmf_state so OTA updates never lose user data.

bmf_state = bmf_state or {}

local function reload()
  local chunk, err = bmf.load_file(bmf.entry)
  if not chunk then
    print("[bmf] app load failed: " .. tostring(err))
    return
  end
  local ok, run_err = pcall(chunk)
  if not ok then
    print("[bmf] app reload failed: " .. tostring(run_err))
  else
    print("[bmf] app loaded from " .. bmf.entry)
  end
end

-- The host calls this on file changes and OTA bundle installs.
bmf_on_reload = reload

reload()
