-- boot.lua is loaded once by the C++ host. It survives all app reloads.
-- State lives in _G.bmf_state so OTA updates never lose user data.
--
-- Reload entry point: the framework shell (shell.lua). The shell owns the
-- launcher/debug screens and loads the project app (bmf.entry) when the
-- user opens it or when a dev-server connection comes up. If the shell
-- itself fails to load, fall back to loading the project app directly so
-- the app is never bricked by a shell bug.

bmf_state = bmf_state or {}

local function load_and_run(path)
  local chunk, err = bmf.load_file(path)
  if not chunk then
    print("[bmf] load failed for " .. tostring(path) .. ": " .. tostring(err))
    return false
  end
  local ok, run_err = pcall(chunk)
  if not ok then
    print("[bmf] run failed for " .. tostring(path) .. ": " .. tostring(run_err))
    return false
  end
  return true
end

local function reload()
  if load_and_run(bmf.shell_entry or "shell.lua") then
    print("[bmf] shell loaded")
    return
  end
  print("[bmf] shell failed; falling back to project app")
  load_and_run(bmf.entry)
end

-- The host calls this on file changes and OTA bundle installs.
bmf_on_reload = reload

reload()
