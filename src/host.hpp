#pragma once

#include <SDL3/SDL.h>

#include <filesystem>
#include <string>

struct lua_State;

namespace Rml {
class RenderInterface;
}

namespace bmf {

// Owns the platform window, LuaJIT VM, RmlUi context and the OTA asset layer.
class Host {
public:
  Host();
  ~Host();

  bool Init(int width, int height, bool smoke_test);
  void Run();
  void Shutdown();

  // Called from Lua via the `bmf` table.
  void Reload();
  bool InstallBundle(const std::string& directory);
  void SetDevUrl(const std::string& url);

  // Called from the Lua bootstrap to read/write framework state.
  lua_State* LuaState() const { return lua_; }

private:
  void PumpEvents();
  void CheckHotReload();
  void SetupLuaGlobals();
  void UpdateEntryScript();
  void ApplyViewport();

  SDL_Window* window_ = nullptr;
  SDL_GLContext gl_context_ = nullptr;
  SDL_Renderer* sdl_renderer_ = nullptr;
  Rml::RenderInterface* renderer_ = nullptr;
  lua_State* lua_ = nullptr;

  int width_ = 0;
  int height_ = 0;
  float dp_ratio_ = 1.0f;
  float safe_top_ = 0.0f;
  bool smoke_test_ = false;
  bool running_ = false;
  bool logged_first_frame_ = false;

  std::string asset_dir_;
  std::string active_dir_;  // OTA-selected directory; empty = built-in assets.
  std::string entry_script_;
  std::string pending_dev_url_;
  bool has_pending_dev_url_ = false;

  std::filesystem::file_time_type last_reload_time_{};
  Uint64 last_watch_tick_ = 0;
};

}  // namespace bmf
