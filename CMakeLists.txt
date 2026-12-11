cmake_minimum_required(VERSION 3.24)
project(bmf VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

include(FetchContent)

# Dependencies are installed by vcpkg in CI (see .github/workflows/build.yml).
find_package(SDL3 CONFIG REQUIRED)
find_package(OpenGL REQUIRED)

# vcpkg exposes LuaJIT through pkg-config, which is the most reliable way to
# locate both its headers and its library across triplets.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(LUAJIT QUIET luajit)
endif()

find_path(BMF_LUAJIT_INCLUDE_DIR NAMES luajit.h lua.h
  HINTS ${LUAJIT_INCLUDE_DIRS}
  PATH_SUFFIXES luajit luajit-2.0 luajit-2.1)
find_library(BMF_LUAJIT_LIBRARY
  NAMES luajit lua51 libluajit-5.1.a libluajit.a liblua51.a
  HINTS ${LUAJIT_LIBRARY_DIRS})
if(NOT BMF_LUAJIT_INCLUDE_DIR OR NOT BMF_LUAJIT_LIBRARY)
  message(FATAL_ERROR
    "LuaJIT not found (include='${BMF_LUAJIT_INCLUDE_DIR}', "
    "library='${BMF_LUAJIT_LIBRARY}'). Install it with vcpkg: vcpkg install luajit")
endif()

add_library(bmf_luajit UNKNOWN IMPORTED)
set_target_properties(bmf_luajit PROPERTIES
  IMPORTED_LOCATION "${BMF_LUAJIT_LIBRARY}"
  INTERFACE_INCLUDE_DIRECTORIES "${BMF_LUAJIT_INCLUDE_DIR}"
)

# RmlUi ships its own FindLuaJIT.cmake; seed its cache so it uses the same
# installation instead of searching independently.
set(LUAJIT_INCLUDE_DIR "${BMF_LUAJIT_INCLUDE_DIR}" CACHE PATH "" FORCE)
set(LUAJIT_LIBRARY "${BMF_LUAJIT_LIBRARY}" CACHE FILEPATH "" FORCE)

# Build RmlUi from source so its Lua plugin is linked against LuaJIT specifically.
set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
set(RMLUI_TESTS OFF CACHE BOOL "" FORCE)
set(RMLUI_FONT_ENGINE "freetype" CACHE STRING "" FORCE)
set(RMLUI_LUA_BINDINGS ON CACHE BOOL "" FORCE)
set(RMLUI_LUA_BINDINGS_LIBRARY "luajit" CACHE STRING "" FORCE)
get_filename_component(BMF_LUA_DIR "${BMF_LUAJIT_INCLUDE_DIR}" DIRECTORY)
set(LUA_DIR "${BMF_LUA_DIR}" CACHE PATH "" FORCE)

FetchContent_Declare(rmlui
  URL https://github.com/mikke89/RmlUi/archive/refs/tags/6.3.tar.gz
)
FetchContent_MakeAvailable(rmlui)

find_package(Threads REQUIRED)

add_executable(bmf
  src/main.cpp
  src/host.cpp
  src/dev_client.cpp
  src/renderer.cpp
  src/net.cpp
)

target_include_directories(bmf PRIVATE src)
target_link_libraries(bmf PRIVATE
  SDL3::SDL3
  OpenGL::GL
  RmlUi::RmlUi
  RmlUi::Lua
  bmf_luajit
  Threads::Threads
)

target_compile_definitions(bmf PRIVATE
  BMF_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
  BMF_FONT_PATH="${rmlui_SOURCE_DIR}/Samples/assets/LatoLatin-Regular.ttf"
)

if(WIN32)
  target_link_libraries(bmf PRIVATE ws2_32)
endif()

if(MSVC)
  target_compile_options(bmf PRIVATE /W3)
else()
  target_compile_options(bmf PRIVATE -Wall -Wextra)
endif()
