cmake_minimum_required(VERSION 3.22)
project(bmf_android LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

find_package(SDL3 CONFIG REQUIRED)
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
  message(FATAL_ERROR "LuaJIT not found for Android (include='${BMF_LUAJIT_INCLUDE_DIR}', lib='${BMF_LUAJIT_LIBRARY}')")
endif()

add_library(bmf_luajit UNKNOWN IMPORTED)
set_target_properties(bmf_luajit PROPERTIES
  IMPORTED_LOCATION "${BMF_LUAJIT_LIBRARY}"
  INTERFACE_INCLUDE_DIRECTORIES "${BMF_LUAJIT_INCLUDE_DIR}"
)
set(LUAJIT_INCLUDE_DIR "${BMF_LUAJIT_INCLUDE_DIR}" CACHE PATH "" FORCE)
set(LUAJIT_LIBRARY "${BMF_LUAJIT_LIBRARY}" CACHE FILEPATH "" FORCE)
get_filename_component(BMF_LUA_DIR "${BMF_LUAJIT_INCLUDE_DIR}" DIRECTORY)
set(LUA_DIR "${BMF_LUA_DIR}" CACHE PATH "" FORCE)

set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
set(RMLUI_TESTS OFF CACHE BOOL "" FORCE)
set(RMLUI_FONT_ENGINE "freetype" CACHE STRING "" FORCE)
set(RMLUI_LUA_BINDINGS ON CACHE BOOL "" FORCE)
set(RMLUI_LUA_BINDINGS_LIBRARY "luajit" CACHE STRING "" FORCE)

FetchContent_Declare(rmlui
  URL https://github.com/mikke89/RmlUi/archive/refs/tags/6.3.tar.gz
)
FetchContent_MakeAvailable(rmlui)

set(BMF_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../src")

# SDL's Java glue expects the native library to be named "main" and to export
# SDL_main (SDL_main.h remaps main() for Android).
find_package(Threads REQUIRED)

add_library(main SHARED
  "${BMF_SRC}/main.cpp"
  "${BMF_SRC}/host.cpp"
  "${BMF_SRC}/dev_client.cpp"
  "${BMF_SRC}/renderer_sdl.cpp"
  "${BMF_SRC}/net.cpp"
)

target_compile_definitions(main PRIVATE
  BMF_ANDROID
  BMF_FONT_PATH="LatoLatin-Regular.ttf"
  BMF_KOTLIN_CLASS="com/shrawan13/bmf/BmfKotlin"
)

find_library(BMF_ICONV_LIBRARY NAMES iconv libiconv)
target_link_libraries(main PRIVATE
  SDL3::SDL3
  RmlUi::RmlUi
  RmlUi::Lua
  bmf_luajit
  Threads::Threads
)
if(BMF_ICONV_LIBRARY)
  target_link_libraries(main PRIVATE "${BMF_ICONV_LIBRARY}")
endif()
