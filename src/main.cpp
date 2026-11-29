#include "host.hpp"

#include <SDL3/SDL.h>

#include <string_view>

#ifdef BMF_ANDROID
// SDLActivity dlsym()s "SDL_main" from libmain.so.
extern "C" int SDL_main(int argc, char** argv) {
#else
int main(int argc, char** argv) {
#endif
  bool smoke_test = false;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--smoke") smoke_test = true;
  }

  SDL_Log("[bmf] main entered");
  bmf::Host host;
  if (!host.Init(1024, 720, smoke_test)) {
    SDL_Log("[bmf] init failed");
    host.Shutdown();
    return 1;
  }
  SDL_Log("[bmf] init ok, entering loop");

  host.Run();
  SDL_Log("[bmf] run ended");
  host.Shutdown();
  return 0;
}
