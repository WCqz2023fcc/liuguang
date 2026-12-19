cmake_minimum_required(VERSION 3.25)
project(ft VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(FT_BUILD_TESTS "Build tests" ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  set(FT_WARNINGS -Wall -Wextra -Wpedantic -Wconversion)
endif()

if(WIN32)
  set(FT_PLATFORM_SOURCES src/platform/process_windows.cpp)
else()
  set(FT_PLATFORM_SOURCES src/platform/process_posix.cpp)
endif()

add_library(ft_core STATIC
  src/core/version.cpp
  ${FT_PLATFORM_SOURCES}
)
target_include_directories(ft_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(ft_core PUBLIC FT_VERSION="${PROJECT_VERSION}")
target_compile_options(ft_core PRIVATE ${FT_WARNINGS})

include(FetchContent)

find_package(CLI11 CONFIG QUIET)
if(NOT CLI11_FOUND)
  FetchContent_Declare(CLI11
    GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
    GIT_TAG v2.4.2
    GIT_SHALLOW TRUE
  )
  FetchContent_MakeAvailable(CLI11)
endif()

add_executable(ft src/cli/main.cpp)
target_link_libraries(ft PRIVATE ft_core CLI11::CLI11)
target_compile_options(ft PRIVATE ${FT_WARNINGS})

if(FT_BUILD_TESTS)
  include(CTest)
  if(BUILD_TESTING)
    add_subdirectory(tests)
  endif()
endif()
