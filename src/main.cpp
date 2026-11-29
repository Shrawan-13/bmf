#include "host.hpp"

#include <SDL3/SDL.h>

#include <string_view>

int main(int argc, char** argv) {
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
