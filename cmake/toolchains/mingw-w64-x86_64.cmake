# Cross-compile ft for 64-bit Windows with MinGW-w64.
#
# Prefer the POSIX-threaded MinGW compiler: ft uses std::thread/std::async and
# the win32 thread model does not provide a complete libstdc++ std::thread
# implementation.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(FT_MINGW_TRIPLE "x86_64-w64-mingw32" CACHE STRING "MinGW-w64 target triple")

find_program(FT_MINGW_CXX
  NAMES "${FT_MINGW_TRIPLE}-g++-posix" "${FT_MINGW_TRIPLE}-g++"
)
if(NOT FT_MINGW_CXX)
  message(FATAL_ERROR
    "MinGW-w64 C++ compiler not found (looked for ${FT_MINGW_TRIPLE}-g++-posix "
    "and ${FT_MINGW_TRIPLE}-g++). Install g++-mingw-w64-x86-64.")
endif()

set(CMAKE_CXX_COMPILER "${FT_MINGW_CXX}" CACHE FILEPATH "MinGW-w64 C++ compiler" FORCE)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
