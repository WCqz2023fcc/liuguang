cmake_minimum_required(VERSION 3.25)
project(ft VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(FT_BUILD_TESTS "Build tests" ON)

if(WIN32)
  option(FT_BUILD_WINDOWS_SMOKE "Build Windows-only process and CLI smoke helpers" ON)
else()
  option(FT_BUILD_WINDOWS_SMOKE "Build Windows-only process and CLI smoke helpers" OFF)
endif()

option(FT_BUILD_GUI "Build the optional Qt 6 Quick/QML GUI" OFF)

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
  src/domain/device_info.cpp
  src/domain/device_state.cpp
  src/domain/device_metrics.cpp
  src/domain/command.cpp
  src/domain/reboot.cpp
  src/domain/output_parser.cpp
  src/services/device_enumerator.cpp
  src/services/device_service.cpp
  src/services/device_info_service.cpp
  src/services/device_metrics_service.cpp
  src/services/reboot_service.cpp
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

# Liuguang's AI assistant support: official quota API parsing and device token,
# BYOK settings, DSH profile generation, prompt/event helpers and the local tool
# policy. Process, HTTP and Qt integration live in the GUI layer.
add_library(ft_ai STATIC
  src/ai/ai_paths.cpp
  src/ai/ai_attachments.cpp
  src/ai/ai_settings.cpp
  src/ai/ai_models.cpp
  src/ai/ai_official.cpp
  src/ai/ai_markdown.cpp
  src/ai/ai_prompt.cpp
  src/ai/ai_events.cpp
  src/ai/ai_profile.cpp
  src/ai/ai_plugins.cpp
  src/ai/ai_dsh.cpp
  src/ai/ai_package.cpp
  src/ai/ai_sessions.cpp
  src/ai/ai_redaction.cpp
  src/ai/ai_tool_summary.cpp
  src/ai/ai_device_book.cpp
  src/ai/ai_recipe.cpp
  src/ai/ai_diagnostics.cpp
  src/ai/ai_share.cpp
)
target_include_directories(ft_ai PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(ft_ai PUBLIC ft_core ft_json)
target_compile_options(ft_ai PRIVATE ${FT_WARNINGS})
target_compile_definitions(ft_ai PRIVATE
  FT_ASSISTANT_PROMPT_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/plugins/liuguang-assistant-prompt"
)

include(FetchContent)

if(NOT CMAKE_CROSSCOMPILING)
  find_package(CLI11 CONFIG QUIET)
endif()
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
  src/cli/reboot_command.cpp
  src/cli/backup_command.cpp
  src/cli/operation_support.cpp
  src/cli/restore_command.cpp
  src/cli/output.cpp
)
target_link_libraries(ft PRIVATE ft_core CLI11::CLI11 ft_json)
target_compile_options(ft PRIVATE ${FT_WARNINGS})

if(FT_BUILD_GUI)
  if(WIN32)
    enable_language(RC)
  endif()
  # Qt Quick Effects / MultiEffect (used by the frosted-glass panels) is
  # available from Qt 6.5 onward.
  find_package(Qt6 6.5 REQUIRED COMPONENTS Quick Qml Concurrent Gui Network)
  add_executable(ft_gui
    src/gui/main.cpp
    src/gui/ai_controller.cpp
    src/gui/ai_controller.h
    src/gui/ai_official_client.cpp
    src/gui/ai_official_client.h
    src/gui/app_backend.cpp
    src/gui/app_backend.h
    src/gui/device_list_model.cpp
    src/gui/device_list_model.h
    src/gui/device_poll_policy.cpp
    src/gui/device_poll_policy.h
    src/gui/device_snapshot_state.cpp
    src/gui/device_snapshot_state.h
    src/gui/notification_center.cpp
    src/gui/notification_center.h
    src/gui/toast_center.cpp
    src/gui/toast_center.h
    src/gui/window_chrome.cpp
    src/gui/window_chrome.h
  )
  set_target_properties(ft_gui PROPERTIES
    AUTOMOC ON
    OUTPUT_NAME "ft-gui"
  )
  if(WIN32)
    set_target_properties(ft_gui PROPERTIES WIN32_EXECUTABLE TRUE)
    configure_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/liuguang.ico"
      "${CMAKE_CURRENT_BINARY_DIR}/liuguang.ico"
      COPYONLY
    )
    configure_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/src/gui/liuguang.rc.in"
      "${CMAKE_CURRENT_BINARY_DIR}/liuguang.rc"
      @ONLY
    )
    target_sources(ft_gui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/liuguang.rc")
  endif()
  target_link_libraries(ft_gui PRIVATE ft_core ft_ai Qt6::Quick Qt6::Qml Qt6::Concurrent Qt6::Gui Qt6::Network)
  target_compile_options(ft_gui PRIVATE ${FT_WARNINGS})

  qt_add_resources(ft_gui "ft_gui_qml"
    PREFIX "/qml"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/gui/qml"
    FILES
      src/gui/qml/AboutPage.qml
      src/gui/qml/AnimatedText.qml
      src/gui/qml/AiPage.qml
      src/gui/qml/AiRiskDialog.qml
      src/gui/qml/AiSettingsPanel.qml
      src/gui/qml/AppIcon.qml
      src/gui/qml/BrandMark.qml
      src/gui/qml/Card.qml
      src/gui/qml/Dashboard.qml
      src/gui/qml/DetailsCard.qml
      src/gui/qml/DeviceInfoCard.qml
      src/gui/qml/DeviceArchivePage.qml
      src/gui/qml/FtButton.qml
      src/gui/qml/FtComboBox.qml
      src/gui/qml/FtTextField.qml
      src/gui/qml/GlassBackdrop.qml
      src/gui/qml/LogPage.qml
      src/gui/qml/Main.qml
      src/gui/qml/MarkdownView.qml
      src/gui/qml/MessageDialog.qml
      src/gui/qml/NavGroup.qml
      src/gui/qml/NavItem.qml
      src/gui/qml/OperationPage.qml
      src/gui/qml/QuickActions.qml
      src/gui/qml/RecipesPage.qml
      src/gui/qml/RecipeRiskDialog.qml
      src/gui/qml/ResourcePanel.qml
      src/gui/qml/RingMetric.qml
      src/gui/qml/SideBar.qml
      src/gui/qml/StatusBar.qml
      src/gui/qml/TaskCapsule.qml
      src/gui/qml/Theme.qml
      src/gui/qml/TitleBar.qml
      src/gui/qml/ToastHost.qml
      src/gui/qml/WindowButton.qml
  )
  qt_add_resources(ft_gui "ft_gui_assets"
    PREFIX "/assets"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    FILES
      assets/background.png
      assets/icons/liuguang-16.png
      assets/icons/liuguang-32.png
      assets/icons/liuguang-48.png
      assets/icons/liuguang-128.png
      assets/icons/liuguang-256.png
      assets/icons/liuguang-512.png
      assets/sponsor/alipay-qr.png
      assets/sponsor/wechat-qr.png
  )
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
