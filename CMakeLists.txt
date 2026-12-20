cmake_minimum_required(VERSION 3.25)
project(ft VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(FT_BUILD_TESTS "Build tests" ON)

if(WIN32)
  option(FT_BUILD_WINDOWS_SMOKE "Build Windows-only process and CLI smoke helpers" ON)
else()
  option(FT_BUILD_WINDOWS_SMOKE "Build Windows-only process and CLI smoke helpers" OFF)
endif()

option(FT_BUILD_GUI "Build the optional Qt 6 Widgets GUI" OFF)

find_package(Threads REQUIRED)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  set(FT_WARNINGS -Wall -Wextra -Wpedantic -Wconversion)
endif()

if(WIN32)
  set(FT_PLATFORM_SOURCES src/platform/process_windows.cpp)
else()
  set(FT_PLATFORM_SOURCES src/platform/process_posix.cpp)
endif()

# Vendored single-header nlohmann/json v3.11.3 (MIT, see third_party/).
add_library(ft_json INTERFACE)
target_include_directories(ft_json INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

add_library(ft_core STATIC
  src/core/version.cpp
  src/core/error.cpp
  src/core/sha256.cpp
  src/domain/device.cpp
  src/domain/device_state.cpp
  src/domain/command.cpp
  src/domain/output_parser.cpp
  src/services/device_enumerator.cpp
  src/services/device_service.cpp
  src/services/flash_service.cpp
  src/services/backup_service.cpp
  src/services/tool_runner.cpp
  src/services/tool_locator.cpp
  src/platform/host.cpp
  src/platform/process_text.cpp
  ${FT_PLATFORM_SOURCES}
)
target_include_directories(ft_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(ft_core PUBLIC FT_VERSION="${PROJECT_VERSION}")
target_compile_options(ft_core PRIVATE ${FT_WARNINGS})
target_link_libraries(ft_core PUBLIC Threads::Threads)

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

add_executable(ft
  src/cli/main.cpp
  src/cli/devices_command.cpp
  src/cli/wait_command.cpp
  src/cli/getvar_command.cpp
  src/cli/flash_command.cpp
  src/cli/backup_command.cpp
  src/cli/operation_support.cpp
  src/cli/restore_command.cpp
  src/cli/output.cpp
)
target_link_libraries(ft PRIVATE ft_core CLI11::CLI11 ft_json)
target_compile_options(ft PRIVATE ${FT_WARNINGS})

if(FT_BUILD_GUI)
  find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent)
  add_executable(ft_gui
    src/gui/main.cpp
    src/gui/main_window.cpp
    src/gui/main_window.h
    src/gui/confirm_dialog.cpp
    src/gui/confirm_dialog.h
  )
  set_target_properties(ft_gui PROPERTIES
    AUTOMOC ON
    OUTPUT_NAME "ft-gui"
  )
  target_link_libraries(ft_gui PRIVATE ft_core Qt6::Widgets Qt6::Concurrent)
  target_compile_options(ft_gui PRIVATE ${FT_WARNINGS})
endif()

if(WIN32 AND FT_BUILD_WINDOWS_SMOKE)
  add_subdirectory(tests/windows)
endif()

if(FT_BUILD_TESTS)
  include(CTest)
  if(BUILD_TESTING)
    add_subdirectory(tests)
  endif()
endif()
