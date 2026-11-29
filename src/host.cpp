#include "host.hpp"

#include "renderer.hpp"

#include <RmlUi/Core.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Lua.h>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

#include <SDL3/SDL_opengl.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

namespace fs = std::filesystem;
namespace bmf {
namespace {

Host* g_host = nullptr;
SDL_Window* g_window = nullptr;

class BmfSystemInterface final : public Rml::SystemInterface {
public:
  double GetElapsedTime() override {
    return static_cast<double>(SDL_GetTicks()) / 1000.0;
  }

  bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
    const char* tag = "info";
    switch (type) {
      case Rml::Log::LT_ERROR:
      case Rml::Log::LT_ASSERT:
        tag = "error";
        break;
      case Rml::Log::LT_WARNING:
        tag = "warn";
        break;
      case Rml::Log::LT_DEBUG:
        tag = "debug";
        break;
      default:
        break;
    }
    SDL_Log("[rmlui:%s] %s", tag, message.c_str());
    return true;
  }

  void ActivateKeyboard(Rml::Vector2f, float) override {
    if (g_window) SDL_StartTextInput(g_window);
  }
  void DeactivateKeyboard() override {
    if (g_window) SDL_StopTextInput(g_window);
  }
};

class BmfFileInterface final : public Rml::FileInterface {
public:
  BmfFileInterface(std::string asset_dir, std::string active_dir)
      : asset_dir_(std::move(asset_dir)), active_dir_(std::move(active_dir)) {}

  void SetActiveDir(std::string dir) { active_dir_ = std::move(dir); }

  Rml::FileHandle Open(const Rml::String& path) override {
    const std::string resolved = Resolve(path);
    FILE* file = resolved.empty() ? nullptr : std::fopen(resolved.c_str(), "rb");
    return file ? reinterpret_cast<Rml::FileHandle>(file) : 0;
  }

  void Close(Rml::FileHandle file) override {
    std::fclose(reinterpret_cast<FILE*>(file));
  }

  size_t Read(void* buffer, size_t size, Rml::FileHandle file) override {
    return std::fread(buffer, 1, size, reinterpret_cast<FILE*>(file));
  }

  bool Seek(Rml::FileHandle file, long offset, int origin) override {
    return std::fseek(reinterpret_cast<FILE*>(file), offset, origin) == 0;
  }

  size_t Tell(Rml::FileHandle file) override {
    return static_cast<size_t>(std::ftell(reinterpret_cast<FILE*>(file)));
  }

private:
  std::string Resolve(const std::string& path) const {
    if (!path.empty() && path[0] == '/') return path;

    if (!active_dir_.empty()) {
      const std::string candidate = active_dir_ + "/" + path;
      if (fs::exists(candidate)) return candidate;
    }
    const std::string builtin = asset_dir_ + "/" + path;
    return fs::exists(builtin) ? builtin : std::string{};
  }

  std::string asset_dir_;
  std::string active_dir_;
};

std::unique_ptr<BmfSystemInterface> g_system;
std::unique_ptr<BmfFileInterface> g_files;

Rml::Input::KeyIdentifier MapKey(SDL_Keycode key) {
  using Rml::Input::KeyIdentifier;
  if (key >= SDLK_A && key <= SDLK_Z)
    return static_cast<KeyIdentifier>(Rml::Input::KI_A + (key - SDLK_A));
  if (key >= SDLK_0 && key <= SDLK_9)
    return static_cast<KeyIdentifier>(Rml::Input::KI_0 + (key - SDLK_0));

  switch (key) {
    case SDLK_SPACE:
      return Rml::Input::KI_SPACE;
    case SDLK_RETURN:
      return Rml::Input::KI_RETURN;
    case SDLK_ESCAPE:
      return Rml::Input::KI_ESCAPE;
    case SDLK_BACKSPACE:
      return Rml::Input::KI_BACK;
    case SDLK_TAB:
      return Rml::Input::KI_TAB;
    case SDLK_UP:
      return Rml::Input::KI_UP;
    case SDLK_DOWN:
      return Rml::Input::KI_DOWN;
    case SDLK_LEFT:
      return Rml::Input::KI_LEFT;
    case SDLK_RIGHT:
      return Rml::Input::KI_RIGHT;
    case SDLK_DELETE:
      return Rml::Input::KI_DELETE;
    case SDLK_HOME:
      return Rml::Input::KI_HOME;
    case SDLK_END:
      return Rml::Input::KI_END;
    case SDLK_PAGEUP:
      return Rml::Input::KI_PRIOR;
    case SDLK_PAGEDOWN:
      return Rml::Input::KI_NEXT;
    default:
      return Rml::Input::KI_UNKNOWN;
  }
}

int KeyModifiers(SDL_Keymod mod) {
  int out = 0;
  if (mod & SDL_KMOD_CTRL) out |= Rml::Input::KM_CTRL;
  if (mod & SDL_KMOD_SHIFT) out |= Rml::Input::KM_SHIFT;
  if (mod & SDL_KMOD_ALT) out |= Rml::Input::KM_ALT;
  if (mod & SDL_KMOD_CAPS) out |= Rml::Input::KM_CAPSLOCK;
  if (mod & SDL_KMOD_GUI) out |= Rml::Input::KM_META;
  return out;
}

int LuaReload(lua_State* L) {
  (void)L;
  g_host->Reload();
  return 0;
}

int LuaInstallBundle(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  lua_pushboolean(L, g_host->InstallBundle(path));
  return 1;
}

}  // namespace

Host::Host() : asset_dir_(BMF_ASSET_DIR) { g_host = this; }

Host::~Host() { g_host = nullptr; }

bool Host::Init(int width, int height, bool smoke_test) {
  width_ = width;
  height_ = height;
  smoke_test_ = smoke_test;

  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_Init failed: %s",
                 SDL_GetError());
    return false;
  }

  window_ = SDL_CreateWindow("BMF — Lua app framework", width_, height_,
                            SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
  g_window = window_;
  if (!window_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_CreateWindow failed: %s",
                 SDL_GetError());
    return false;
  }

  gl_context_ = SDL_GL_CreateContext(window_);
  if (!gl_context_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_GL_CreateContext failed: %s",
                 SDL_GetError());
    return false;
  }
  SDL_GL_SetSwapInterval(1);

  renderer_ = new GlRenderer();
  g_system = std::make_unique<BmfSystemInterface>();
  g_files = std::make_unique<BmfFileInterface>(asset_dir_, active_dir_);

  Rml::SetSystemInterface(g_system.get());
  Rml::SetRenderInterface(renderer_);
  Rml::SetFileInterface(g_files.get());

  if (!Rml::Initialise()) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Rml::Initialise failed");
    return false;
  }
  renderer_->Initialise();

  lua_ = luaL_newstate();
  luaL_openlibs(lua_);
  Rml::Lua::Initialise(lua_);
  SetupLuaGlobals();

  const std::string boot = asset_dir_ + "/boot.lua";
  if (luaL_dofile(lua_, boot.c_str()) != LUA_OK) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "boot.lua failed: %s",
                 lua_tostring(lua_, -1));
    return false;
  }

  last_reload_time_ = fs::last_write_time(asset_dir_ + "/app.lua");
  SDL_StartTextInput(window_);
  return true;
}

void Host::SetupLuaGlobals() {
  lua_newtable(lua_);

  lua_pushstring(lua_, "0.1.0");
  lua_setfield(lua_, -2, "version");
  lua_pushinteger(lua_, width_);
  lua_setfield(lua_, -2, "width");
  lua_pushinteger(lua_, height_);
  lua_setfield(lua_, -2, "height");
  lua_pushstring(lua_, BMF_FONT_PATH);
  lua_setfield(lua_, -2, "font_path");
  lua_pushstring(lua_, asset_dir_.c_str());
  lua_setfield(lua_, -2, "asset_dir");

  lua_pushcfunction(lua_, LuaReload);
  lua_setfield(lua_, -2, "reload");
  lua_pushcfunction(lua_, LuaInstallBundle);
  lua_setfield(lua_, -2, "install_bundle");

  lua_setglobal(lua_, "bmf");
  UpdateEntryScript();
}

void Host::ApplyViewport() {
  glViewport(0, 0, width_, height_);
  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glOrtho(0, width_, height_, 0, -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();
}

void Host::PumpEvents() {
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    Rml::Context* context = Rml::GetContext("main");
    switch (event.type) {
      case SDL_EVENT_QUIT:
        running_ = false;
        break;
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        running_ = false;
        break;
      case SDL_EVENT_WINDOW_RESIZED:
        SDL_GetWindowSize(window_, &width_, &height_);
        if (context) context->SetDimensions({width_, height_});
        ApplyViewport();
        break;
      case SDL_EVENT_MOUSE_MOTION:
        if (context)
          context->ProcessMouseMove(static_cast<int>(event.motion.x),
                                    static_cast<int>(event.motion.y),
                                    KeyModifiers(SDL_GetModState()));
        break;
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (context)
          context->ProcessMouseButtonDown(static_cast<int>(event.button.button) - 1,
                                          KeyModifiers(SDL_GetModState()));
        break;
      case SDL_EVENT_MOUSE_BUTTON_UP:
        if (context)
          context->ProcessMouseButtonUp(static_cast<int>(event.button.button) - 1,
                                        KeyModifiers(SDL_GetModState()));
        break;
      case SDL_EVENT_MOUSE_WHEEL:
        if (context)
          context->ProcessMouseWheel(
              Rml::Vector2f{event.wheel.x * -16.0f, event.wheel.y * -16.0f},
              KeyModifiers(SDL_GetModState()));
        break;
      case SDL_EVENT_KEY_DOWN:
        if (context && !event.key.repeat)
          context->ProcessKeyDown(MapKey(event.key.key),
                                  KeyModifiers(SDL_GetModState()));
        break;
      case SDL_EVENT_KEY_UP:
        if (context)
          context->ProcessKeyUp(MapKey(event.key.key),
                                KeyModifiers(SDL_GetModState()));
        break;
      case SDL_EVENT_TEXT_INPUT:
        if (context) context->ProcessTextInput(Rml::String(event.text.text));
        break;
      default:
        break;
    }
  }
}

void Host::CheckHotReload() {
  const Uint64 now = SDL_GetTicks();
  if (now - last_watch_tick_ < 250) return;
  last_watch_tick_ = now;

  const std::vector<std::string> watched = {"app.lua", "app.rml", "app.rcss"};
  fs::file_time_type newest = last_reload_time_;
  bool changed = false;
  for (const auto& name : watched) {
    std::error_code ec;
    const auto stamp = fs::last_write_time(asset_dir_ + "/" + name, ec);
    if (!ec) {
      if (stamp > newest) {
        newest = stamp;
        changed = true;
      }
    }
  }
  if (changed) {
    SDL_Log("Hot reload: source changed");
    last_reload_time_ = newest;
    Reload();
  }
}

void Host::Reload() {
  if (!lua_) return;

  lua_getglobal(lua_, "bmf_on_reload");
  if (lua_isnil(lua_, -1)) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "bmf_on_reload is not defined by boot.lua");
    lua_pop(lua_, 1);
    return;
  }
  if (lua_pcall(lua_, 0, 0, 0) != LUA_OK) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Lua reload failed: %s",
                 lua_tostring(lua_, -1));
    lua_pop(lua_, 1);
    return;
  }
}

bool Host::InstallBundle(const std::string& directory) {
  std::error_code ec;
  if (!fs::is_directory(directory, ec) ||
      !fs::exists(fs::path(directory) / "manifest.json", ec)) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Invalid bundle (missing manifest.json): %s",
                 directory.c_str());
    return false;
  }

  active_dir_ = directory;
  g_files->SetActiveDir(active_dir_);
  UpdateEntryScript();
  Reload();
  SDL_Log("Installed bundle: %s", directory.c_str());
  return true;
}

void Host::UpdateEntryScript() {
  entry_script_.clear();
  if (!active_dir_.empty()) {
    const std::string candidate = active_dir_ + "/app.lua";
    if (fs::exists(candidate)) entry_script_ = candidate;
  }
  if (entry_script_.empty()) entry_script_ = asset_dir_ + "/app.lua";

  if (lua_) {
    lua_getglobal(lua_, "bmf");
    lua_pushstring(lua_, entry_script_.c_str());
    lua_setfield(lua_, -2, "entry");
    lua_pop(lua_, 1);
  }
}

void Host::Run() {
  running_ = true;
  Uint32 frames = 0;
  ApplyViewport();

  while (running_) {
    PumpEvents();
    Rml::Context* context = Rml::GetContext("main");
    if (context) {
      context->Update();
      glClearColor(0.08f, 0.09f, 0.12f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      context->Render();
    }
    SDL_GL_SwapWindow(window_);
    CheckHotReload();

    if (smoke_test_ && ++frames >= 30) running_ = false;
  }
}

void Host::Shutdown() {
  // The Lua plugin was given an external state, so we must close it ourselves
  // and only after Rml::Shutdown().
  Rml::Shutdown();
  if (lua_) {
    lua_close(lua_);
    lua_ = nullptr;
  }
  if (renderer_) {
    renderer_->Shutdown();
    delete renderer_;
    renderer_ = nullptr;
  }
  g_files.reset();
  g_system.reset();
  if (gl_context_) {
    SDL_GL_DestroyContext(gl_context_);
    gl_context_ = nullptr;
  }
  if (window_) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
    g_window = nullptr;
  }
  SDL_Quit();
}

}  // namespace bmf
