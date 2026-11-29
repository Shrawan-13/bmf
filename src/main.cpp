#include "host.hpp"

#include <SDL3/SDL.h>

#include <string_view>

int main(int argc, char** argv) {
  bool smoke_test = false;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--smoke") smoke_test = true;
  }

  bmf::Host host;
  if (!host.Init(1024, 720, smoke_test)) {
    host.Shutdown();
    return 1;
  }

  host.Run();
  host.Shutdown();
  return 0;
}
