#include "host.hpp"

#ifdef BMF_ANDROID
#include "renderer_sdl.hpp"
#else
#include "renderer.hpp"
#endif

#include "net.hpp"

#include <RmlUi/Core.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Lua.h>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

#include <SDL3/SDL_iostream.h>
#ifdef BMF_ANDROID
#include <SDL3/SDL_system.h>
#include <jni.h>
#else
#include <SDL3/SDL_opengl.h>
#endif

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
namespace bmf {
namespace {

Host* g_host = nullptr;
SDL_Window* g_window = nullptr;
float g_dp_ratio = 1.0f;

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
    SDL_Log("[bmf] IME activated");
    if (g_window) SDL_StartTextInput(g_window);
  }
  void DeactivateKeyboard() override {
    SDL_Log("[bmf] IME deactivated");
    if (g_window) SDL_StopTextInput(g_window);
  }
};

class BmfFileInterface final : public Rml::FileInterface {
public:
  BmfFileInterface(std::string asset_dir, std::string active_dir)
      : asset_dir_(std::move(asset_dir)), active_dir_(std::move(active_dir)) {}

  void SetActiveDir(std::string dir) { active_dir_ = std::move(dir); }

#ifdef BMF_ANDROID
  // SDL resolves relative paths against the APK assets directory on Android.
  Rml::FileHandle Open(const Rml::String& path) override {
    SDL_IOStream* io = SDL_IOFromFile(path.c_str(), "rb");
    return reinterpret_cast<Rml::FileHandle>(io);
  }

  void Close(Rml::FileHandle file) override {
    SDL_CloseIO(reinterpret_cast<SDL_IOStream*>(file));
  }

  size_t Read(void* buffer, size_t size, Rml::FileHandle file) override {
    return SDL_ReadIO(reinterpret_cast<SDL_IOStream*>(file), buffer, size);
  }

  bool Seek(Rml::FileHandle file, long offset, int origin) override {
    const SDL_IOWhence whence = origin == SEEK_SET
                                    ? SDL_IO_SEEK_SET
                                    : (origin == SEEK_END ? SDL_IO_SEEK_END
                                                          : SDL_IO_SEEK_CUR);
    return SDL_SeekIO(reinterpret_cast<SDL_IOStream*>(file), offset, whence) >=
           0;
  }

  size_t Tell(Rml::FileHandle file) override {
    return static_cast<size_t>(SDL_TellIO(reinterpret_cast<SDL_IOStream*>(file)));
  }
#else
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
#endif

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

int g_dev_version = 0;
std::unordered_map<std::string, std::string> g_dev_hashes;

// Reads a text asset through SDL's IO layer so it works both from disk and
// from the APK assets directory.
std::vector<std::string> SplitLines(const std::string& text) {
  std::vector<std::string> lines;
  size_t start = 0;
  while (start < text.size()) {
    const size_t end = text.find('\n', start);
    lines.push_back(text.substr(start, end == std::string::npos
                                           ? std::string::npos
                                           : end - start));
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return lines;
}

bool ParseFileLine(const std::string& line, std::string& path,
                   std::string& hash) {
  if (line.compare(0, 5, "FILE ") != 0) return false;
  const std::string rest = line.substr(5);
  const size_t first = rest.find(' ');
  if (first == std::string::npos) return false;
  path = rest.substr(0, first);
  const size_t second = rest.find(' ', first + 1);
  hash = rest.substr(first + 1, second == std::string::npos
                                     ? std::string::npos
                                     : second - first - 1);
  return !path.empty() && !hash.empty();
}

std::string ReadFileText(const std::string& path) {
  SDL_IOStream* io = SDL_IOFromFile(path.c_str(), "rb");
  if (!io) return {};
  std::string data;
  char buffer[4096];
  size_t read = 0;
  while ((read = SDL_ReadIO(io, buffer, sizeof(buffer))) > 0)
    data.append(buffer, read);
  SDL_CloseIO(io);
  return data;
}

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

int LuaLoadFile(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  const std::string data = ReadFileText(path);
  if (data.empty()) {
    lua_pushnil(L);
    lua_pushfstring(L, "cannot read %s", path);
    return 2;
  }
  if (luaL_loadbuffer(L, data.data(), data.size(), path) != LUA_OK) {
    lua_pushnil(L);
    lua_pushstring(L, lua_tostring(L, -1));
    return 2;
  }
  return 1;
}

int LuaCreateContext(lua_State* L) {
  const char* name = luaL_checkstring(L, 1);
  const int width = static_cast<int>(luaL_checkinteger(L, 2));
  const int height = static_cast<int>(luaL_checkinteger(L, 3));
  Rml::Context* context = Rml::GetContext(name);
  if (!context) {
    context = Rml::CreateContext(name, {width, height});
    if (context) context->SetDensityIndependentPixelRatio(g_dp_ratio);
  }
  SDL_Log("[bmf] create_context(%s, %dx%d) -> %p", name, width, height,
          static_cast<void*>(context));
  lua_pushboolean(L, context != nullptr);
  return 1;
}

int LuaLoadFont(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  const bool ok = Rml::LoadFontFace(path);
  SDL_Log("[bmf] load_font(%s) -> %d", path, ok ? 1 : 0);
  lua_pushboolean(L, ok);
  return 1;
}

#ifdef BMF_ANDROID
extern "C" JNIEXPORT void JNICALL
Java_com_shrawan13_bmf_BmfActivity_onDevUrl(JNIEnv* env, jclass, jstring url) {
  if (!g_host || !url) return;
  const char* chars = env->GetStringUTFChars(url, nullptr);
  g_host->SetDevUrl(chars ? chars : "");
  if (chars) env->ReleaseStringUTFChars(url, chars);
}
#endif

int LuaScanQr(lua_State* L) {
  (void)L;
#ifdef BMF_ANDROID
  JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (!env || !activity) return 0;
  jclass cls = env->GetObjectClass(activity);
  jmethodID method = env->GetMethodID(cls, "scanDevUrl", "()V");
  if (method) env->CallVoidMethod(activity, method);
#endif
  return 0;
}

int LuaDevPoll(lua_State* L) {
  const char* url_ptr = luaL_optstring(L, 1, nullptr);
  if (!url_ptr || url_ptr[0] == '\0') return 0;
  const std::string url = url_ptr;

  std::string manifest;
  if (!bmf::HttpGet(url + "/api/manifest", manifest)) {
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "[bmf] dev poll failed: %s",
                url.c_str());
    return 0;
  }

  static const std::string version_prefix = "VERSION ";
  int version = 0;
  for (const auto& line : SplitLines(manifest)) {
    if (line.compare(0, version_prefix.size(), version_prefix) == 0) {
      version = std::atoi(line.c_str() + version_prefix.size());
      break;
    }
  }
  if (version == 0 || version == g_dev_version) return 0;

  bool changed = false;
  for (const auto& line : SplitLines(manifest)) {
    std::string path, hash;
    if (!ParseFileLine(line, path, hash)) continue;
    if (g_dev_hashes[path] == hash) continue;

    std::string body;
    if (!bmf::HttpGet(url + "/api/file/" + path, body)) continue;
    if (bmf::WriteDevFile(path, body)) {
      g_dev_hashes[path] = hash;
      changed = true;
    }
  }

  SDL_Log("[bmf] dev poll v=%d changed=%d", version, changed ? 1 : 0);
  g_dev_version = version;
  if (changed) g_host->Reload();
  lua_pushinteger(L, version);
  return 1;
}

// bmf.kotlin("example.greet", "{\"name\":\"Ada\"}") -> "{\"result\":\"...\"}"
// Single JNI entry point (BmfKotlin.dispatch) for all Java/Kotlin modules, so
// adding a Kotlin module never requires native changes beyond a rebuild.
int LuaKotlin(lua_State* L) {
  const char* name = luaL_checkstring(L, 1);
  const char* args = luaL_optstring(L, 2, "{}");

#ifdef BMF_ANDROID
  JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  if (!env) {
    lua_pushstring(L, "{\"error\":\"no JNIEnv\"}");
    return 1;
  }
#ifndef BMF_KOTLIN_CLASS
#define BMF_KOTLIN_CLASS "com/shrawan13/bmf/BmfKotlin"
#endif
  jclass cls = env->FindClass(BMF_KOTLIN_CLASS);
  if (!cls) {
    if (env->ExceptionCheck()) env->ExceptionClear();
    lua_pushstring(L, "{\"error\":\"BmfKotlin class not found\"}");
    return 1;
  }
  jmethodID method = env->GetStaticMethodID(
      cls, "dispatch", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
  if (!method) {
    if (env->ExceptionCheck()) env->ExceptionClear();
    lua_pushstring(L, "{\"error\":\"BmfKotlin.dispatch not found\"}");
    return 1;
  }
  jstring jname = env->NewStringUTF(name);
  jstring jargs = env->NewStringUTF(args);
  jstring result = static_cast<jstring>(
      env->CallStaticObjectMethod(cls, method, jname, jargs));
  env->DeleteLocalRef(jname);
  env->DeleteLocalRef(jargs);
  if (env->ExceptionCheck()) {
    env->ExceptionDescribe();
    env->ExceptionClear();
    lua_pushstring(L, "{\"error\":\"Kotlin dispatch threw\"}");
    return 1;
  }
  if (!result) {
    lua_pushstring(L, "{}");
    return 1;
  }
  const char* chars = env->GetStringUTFChars(result, nullptr);
  lua_pushstring(L, chars ? chars : "{}");
  if (chars) env->ReleaseStringUTFChars(result, chars);
  env->DeleteLocalRef(result);
  return 1;
#else
  (void)name;
  (void)args;
  lua_pushstring(L, "{\"error\":\"kotlin bridge is Android-only\"}");
  return 1;
#endif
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

#ifdef BMF_ANDROID
Host::Host() : asset_dir_("assets") { g_host = this; }
#else
Host::Host() : asset_dir_(BMF_ASSET_DIR) { g_host = this; }
#endif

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
  SDL_Log("[bmf] SDL init ok");

  window_ = SDL_CreateWindow("BMF — Lua app framework", width_, height_,
                            SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
  g_window = window_;
#ifdef BMF_ANDROID
  SDL_GetWindowSize(window_, &width_, &height_);
  dp_ratio_ = SDL_GetWindowPixelDensity(window_);
  // SDL reports 1.0 density on Android NativeActivity; ask Java for the real
  // display density so RmlUi `dp` units scale correctly.
  if (JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv())) {
    if (jobject activity = static_cast<jobject>(SDL_GetAndroidActivity())) {
      jclass cls = env->GetObjectClass(activity);
      jmethodID getter = env->GetMethodID(cls, "getDisplayDensity", "()F");
      if (getter) dp_ratio_ = env->CallFloatMethod(activity, getter);
    }
  }
  SDL_Rect safe{};
  if (SDL_GetWindowSafeArea(window_, &safe) && dp_ratio_ > 0.0f)
    safe_top_ = static_cast<float>(safe.y) / dp_ratio_;
#else
  dp_ratio_ = SDL_GetWindowDisplayScale(window_);
#endif
  if (dp_ratio_ <= 0.0f) dp_ratio_ = 1.0f;
  g_dp_ratio = dp_ratio_;
  if (!window_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_CreateWindow failed: %s",
                 SDL_GetError());
    return false;
  }

#ifdef BMF_ANDROID
  sdl_renderer_ = SDL_CreateRenderer(window_, nullptr);
  if (!sdl_renderer_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_CreateRenderer failed: %s",
                 SDL_GetError());
    return false;
  }
  renderer_ = new SdlRenderer(sdl_renderer_);
  SDL_Log("[bmf] SDL renderer created");
#else
  gl_context_ = SDL_GL_CreateContext(window_);
  if (!gl_context_) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SDL_GL_CreateContext failed: %s",
                 SDL_GetError());
    return false;
  }
  SDL_GL_SetSwapInterval(1);
  GlRenderer* gl_renderer = new GlRenderer();
  renderer_ = gl_renderer;
#endif
  g_system = std::make_unique<BmfSystemInterface>();
  g_files = std::make_unique<BmfFileInterface>(asset_dir_, active_dir_);

  Rml::SetSystemInterface(g_system.get());
  Rml::SetRenderInterface(renderer_);
  Rml::SetFileInterface(g_files.get());

  if (!Rml::Initialise()) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Rml::Initialise failed");
    return false;
  }
  SDL_Log("[bmf] RmlUi init ok");
#ifndef BMF_ANDROID
  static_cast<GlRenderer*>(renderer_)->Initialise();
#endif

  lua_ = luaL_newstate();
  luaL_openlibs(lua_);
  Rml::Lua::Initialise(lua_);
  SetupLuaGlobals();
  SDL_Log("[bmf] LuaJIT init ok");

#ifdef BMF_ANDROID
  const std::string boot_path = "boot.lua";
#else
  const std::string boot_path = asset_dir_ + "/boot.lua";
#endif
  const std::string boot_source = ReadFileText(boot_path);
  if (boot_source.empty() ||
      luaL_loadbuffer(lua_, boot_source.data(), boot_source.size(),
                      "boot.lua") != LUA_OK ||
      lua_pcall(lua_, 0, 0, 0) != LUA_OK) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "boot.lua failed: %s",
                 lua_tostring(lua_, -1));
    return false;
  }

  {
    std::error_code ec;
    last_reload_time_ = fs::last_write_time(asset_dir_ + "/app.lua", ec);
    if (ec) last_reload_time_ = {};
  }
  // Do not call SDL_StartTextInput() here: on Android that opens the soft
  // keyboard immediately. RmlUi calls ActivateKeyboard() when a text field is
  // actually focused, and that is where text input should be started.
  SDL_Log("[bmf] init complete: window=%dx%d", width_, height_);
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
#ifdef BMF_ANDROID
  lua_pushboolean(lua_, 1);
#else
  lua_pushboolean(lua_, 0);
#endif
  lua_setfield(lua_, -2, "is_android");

  std::string dev_url = ReadFileText(
#ifdef BMF_ANDROID
      "dev_url.txt"
#else
      asset_dir_ + "/dev_url.txt"
#endif
  );
  while (!dev_url.empty() &&
         (dev_url.back() == '\n' || dev_url.back() == '\r' || dev_url.back() == ' '))
    dev_url.pop_back();
#ifdef BMF_ANDROID
  if (JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv())) {
    if (jobject activity = static_cast<jobject>(SDL_GetAndroidActivity())) {
      jclass cls = env->GetObjectClass(activity);
      jmethodID getter = env->GetMethodID(cls, "getDevUrl", "()Ljava/lang/String;");
      if (getter) {
        jstring value = static_cast<jstring>(env->CallObjectMethod(activity, getter));
        if (value) {
          const char* chars = env->GetStringUTFChars(value, nullptr);
          if (chars) dev_url = chars;
          env->ReleaseStringUTFChars(value, chars);
        }
      }
    }
  }
#endif
  lua_pushstring(lua_, dev_url.c_str());
  lua_setfield(lua_, -2, "dev_url");
  lua_pushstring(lua_, "bmf");
  lua_setfield(lua_, -2, "app_id");
  lua_pushnumber(lua_, dp_ratio_);
  lua_setfield(lua_, -2, "scale");
  lua_pushnumber(lua_, safe_top_);
  lua_setfield(lua_, -2, "safe_top");

  lua_pushcfunction(lua_, LuaKotlin);
  lua_setfield(lua_, -2, "kotlin");
  lua_pushcfunction(lua_, LuaDevPoll);
  lua_setfield(lua_, -2, "dev_poll");
  lua_pushcfunction(lua_, LuaScanQr);
  lua_setfield(lua_, -2, "scan_qr");
  lua_pushcfunction(lua_, LuaCreateContext);
  lua_setfield(lua_, -2, "create_context");
  lua_pushcfunction(lua_, LuaLoadFont);
  lua_setfield(lua_, -2, "load_font");
  lua_pushcfunction(lua_, LuaLoadFile);
  lua_setfield(lua_, -2, "load_file");
  lua_pushcfunction(lua_, LuaReload);
  lua_setfield(lua_, -2, "reload");
  lua_pushcfunction(lua_, LuaInstallBundle);
  lua_setfield(lua_, -2, "install_bundle");

  lua_setglobal(lua_, "bmf");
  UpdateEntryScript();
}

void Host::ApplyViewport() {
#ifdef BMF_ANDROID
  SDL_SetRenderScale(sdl_renderer_, 1.0f, 1.0f);
#else
  glViewport(0, 0, width_, height_);
  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glOrtho(0, width_, height_, 0, -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();
#endif
}

void Host::PumpEvents() {
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    Rml::Context* context = Rml::GetContext("main");
    switch (event.type) {
      case SDL_EVENT_QUIT:
#ifndef BMF_ANDROID
        // On Android, SDL emits QUIT when the activity goes to the background.
        // Exiting here kills the native thread permanently, so hot reload and
        // rendering never resume when the app returns to the foreground.
        running_ = false;
#endif
        break;
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
#ifndef BMF_ANDROID
        running_ = false;
#endif
        break;
      case SDL_EVENT_WINDOW_RESIZED:
        SDL_GetWindowSize(window_, &width_, &height_);
        if (context) context->SetDimensions({width_, height_});
        ApplyViewport();
        break;
#ifndef BMF_ANDROID
      // On Android, SDL synthesizes mouse events from touches. Handling both
      // sends duplicate touches into RmlUi ("touch start for an already
      // started touch"), so the finger events below are authoritative.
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
#endif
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
      case SDL_EVENT_FINGER_MOTION:
        if (context)
          context->ProcessTouchMove(
              {{event.tfinger.fingerID,
                {event.tfinger.x * width_, event.tfinger.y * height_}}},
              KeyModifiers(SDL_GetModState()));
        break;
      case SDL_EVENT_FINGER_DOWN:
        if (context)
          context->ProcessTouchStart(
              {{event.tfinger.fingerID,
                {event.tfinger.x * width_, event.tfinger.y * height_}}},
              KeyModifiers(SDL_GetModState()));
        break;
      case SDL_EVENT_FINGER_UP:
        if (context)
          context->ProcessTouchEnd(
              {{event.tfinger.fingerID,
                {event.tfinger.x * width_, event.tfinger.y * height_}}},
              KeyModifiers(SDL_GetModState()));
        break;
      default:
        break;
    }
  }
}

void Host::CheckHotReload() {
#ifdef BMF_ANDROID
  return;  // Assets live inside the APK; updates arrive via install_bundle().
#endif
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

void Host::SetDevUrl(const std::string& url) {
  // Called from the Android UI thread: never touch Lua here. The render loop
  // picks this up and applies it on the Lua/SDL thread.
  pending_dev_url_ = url;
  has_pending_dev_url_ = true;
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
    std::error_code ec;
    if (fs::exists(candidate, ec)) entry_script_ = candidate;
  }
#ifdef BMF_ANDROID
  if (entry_script_.empty()) entry_script_ = "app.lua";
#else
  if (entry_script_.empty()) entry_script_ = asset_dir_ + "/app.lua";
#endif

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
  Uint32 last_tick = SDL_GetTicks();
  ApplyViewport();

  while (running_) {
    PumpEvents();

    if (has_pending_dev_url_) {
      has_pending_dev_url_ = false;
      SDL_Log("[bmf] dev url set to %s", pending_dev_url_.c_str());
      lua_getglobal(lua_, "bmf");
      lua_pushstring(lua_, pending_dev_url_.c_str());
      lua_setfield(lua_, -2, "dev_url");
      lua_pop(lua_, 1);
      Reload();
    }

    const Uint32 now = SDL_GetTicks();
    if (now - last_tick >= 1000) {
      static bool logged_tick = false;
      if (!logged_tick) {
        logged_tick = true;
        SDL_Log("[bmf] tick loop running");
      }
      last_tick = now;
      lua_getglobal(lua_, "bmf_on_tick");
      if (lua_isfunction(lua_, -1)) {
        if (lua_pcall(lua_, 0, 0, 0) != LUA_OK) {
          SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "bmf_on_tick failed: %s",
                      lua_tostring(lua_, -1));
          lua_pop(lua_, 1);
        }
      } else {
        lua_pop(lua_, 1);
      }
    }
    Rml::Context* context = Rml::GetContext("main");
    if (context) {
      context->Update();
      if (!logged_first_frame_) {
        logged_first_frame_ = true;
        float sx = 1.f, sy = 1.f;
        int lw = 0, lh = 0;
        SDL_GetRenderScale(sdl_renderer_, &sx, &sy);
        SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
        SDL_GetRenderLogicalPresentation(sdl_renderer_, &lw, &lh, &mode);
        SDL_Log("[bmf] first frame: docs=%d dims=%dx%d dp=%f safe=%f "
                "render_scale=%f,%f logical=%dx%d mode=%d",
                context->GetNumDocuments(), context->GetDimensions().x,
                context->GetDimensions().y, g_dp_ratio, safe_top_, sx, sy, lw,
                lh, static_cast<int>(mode));
      }
#ifdef BMF_ANDROID
      SDL_SetRenderDrawColor(sdl_renderer_, 20, 23, 30, 255);
      SDL_RenderClear(sdl_renderer_);
      context->Render();
      SDL_RenderPresent(sdl_renderer_);
#else
      glClearColor(0.08f, 0.09f, 0.12f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      context->Render();
      SDL_GL_SwapWindow(window_);
#endif
    }
#ifndef BMF_ANDROID
    if (!context) SDL_GL_SwapWindow(window_);
#endif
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
#ifndef BMF_ANDROID
    static_cast<GlRenderer*>(renderer_)->Shutdown();
#endif
    delete renderer_;
    renderer_ = nullptr;
  }
  if (sdl_renderer_) {
    SDL_DestroyRenderer(sdl_renderer_);
    sdl_renderer_ = nullptr;
  }
  g_files.reset();
  g_system.reset();
#ifndef BMF_ANDROID
  if (gl_context_) {
    SDL_GL_DestroyContext(gl_context_);
    gl_context_ = nullptr;
  }
#endif
  if (window_) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
    g_window = nullptr;
  }
  SDL_Quit();
}

}  // namespace bmf
