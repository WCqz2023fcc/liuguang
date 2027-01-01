FetchContent_Declare(googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.15.2
  GIT_SHALLOW TRUE
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(ft_tests
  test_version.cpp
  test_process.cpp
  test_error.cpp
  test_text.cpp
  test_sha256.cpp
  test_flash_service.cpp
  test_backup_service.cpp
  test_output_parser.cpp
  test_command_builder.cpp
  test_device_state.cpp
  test_device_enumerator.cpp
  test_device_service.cpp
  test_device_poll_policy.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_poll_policy.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_poll_policy.h
  test_device_snapshot.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_snapshot_state.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_snapshot_state.h
  test_device_info.cpp
  test_device_info_service.cpp
  test_device_metrics.cpp
  test_device_metrics_service.cpp
  test_reboot.cpp
  test_reboot_service.cpp
  test_cli.cpp
  test_tool_locator.cpp
  test_ai_settings.cpp
  test_ai_official.cpp
  test_ai_attachments.cpp
  test_ai_models.cpp
  test_ai_markdown.cpp
  test_ai_prompt.cpp
  test_ai_events.cpp
  test_ai_profile.cpp
  test_ai_plugins.cpp
  test_ai_package.cpp
  test_ai_sessions.cpp
  test_ai_access.cpp
  test_ai_tool_summary.cpp
  test_ai_device_book.cpp
  test_ai_recipe.cpp
  test_ai_diagnostics.cpp
  test_ai_share.cpp
)
target_link_libraries(ft_tests PRIVATE ft_core ft_ai ft_json GTest::gtest_main)
target_compile_definitions(ft_tests PRIVATE
  FT_BINARY="$<TARGET_FILE:ft>"
  FT_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)
target_compile_options(ft_tests PRIVATE ${FT_WARNINGS})
add_dependencies(ft_tests ft)

add_executable(ft_ai_profile_tool ai/profile_tool.cpp)
target_link_libraries(ft_ai_profile_tool PRIVATE ft_ai ft_json)
target_compile_options(ft_ai_profile_tool PRIVATE ${FT_WARNINGS})

find_package(Qt6 6.5 QUIET COMPONENTS Core Network)
if(Qt6_FOUND)
  add_executable(ft_ai_official_smoke
    ai/official_client_tool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_official_client.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_official_client.h
  )
  set_target_properties(ft_ai_official_smoke PROPERTIES AUTOMOC ON)
  target_link_libraries(ft_ai_official_smoke PRIVATE ft_ai Qt6::Core Qt6::Network)
  target_compile_options(ft_ai_official_smoke PRIVATE ${FT_WARNINGS})

  add_executable(ft_ai_share_smoke
    ai/share_client_tool.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_official_client.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_official_client.h
  )
  set_target_properties(ft_ai_share_smoke PROPERTIES AUTOMOC ON)
  target_link_libraries(ft_ai_share_smoke PRIVATE ft_ai Qt6::Core Qt6::Network)
  target_compile_options(ft_ai_share_smoke PRIVATE ${FT_WARNINGS})

  find_package(Qt6 6.5 QUIET COMPONENTS Gui Concurrent)
  if(Qt6Gui_FOUND AND Qt6Concurrent_FOUND)
    add_executable(ft_ai_official_gate_smoke
      ai/official_gate_tool.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_controller.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_controller.h
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_official_client.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_official_client.h
    )
    set_target_properties(ft_ai_official_gate_smoke PROPERTIES AUTOMOC ON)
    target_link_libraries(ft_ai_official_gate_smoke PRIVATE
      ft_core ft_ai Qt6::Core Qt6::Network Qt6::Gui Qt6::Concurrent
    )
    target_compile_options(ft_ai_official_gate_smoke PRIVATE ${FT_WARNINGS})
  endif()

  add_executable(ft_gui_notifications_test
    gui_notifications_test.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/notification_center.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/notification_center.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/toast_center.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/toast_center.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_list_model.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_list_model.h
  )
  set_target_properties(ft_gui_notifications_test PROPERTIES AUTOMOC ON)
  target_include_directories(ft_gui_notifications_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
  )
  target_link_libraries(ft_gui_notifications_test PRIVATE GTest::gtest Qt6::Core)
  target_compile_options(ft_gui_notifications_test PRIVATE ${FT_WARNINGS})

  if(TARGET Qt6::Gui AND TARGET Qt6::Concurrent)
    add_executable(ft_gui_backend_test
      gui_backend_test.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/app_backend.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/app_backend.h
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_controller.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_controller.h
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_official_client.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/ai_official_client.h
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_list_model.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_list_model.h
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_poll_policy.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_poll_policy.h
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_snapshot_state.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/device_snapshot_state.h
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/notification_center.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/notification_center.h
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/toast_center.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../src/gui/toast_center.h
    )
    set_target_properties(ft_gui_backend_test PROPERTIES AUTOMOC ON)
    target_include_directories(ft_gui_backend_test PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/../src
    )
    target_link_libraries(ft_gui_backend_test PRIVATE
      ft_core ft_ai Qt6::Core Qt6::Network Qt6::Gui Qt6::Concurrent GTest::gtest_main
    )
    target_compile_options(ft_gui_backend_test PRIVATE ${FT_WARNINGS})
  endif()
endif()

include(GoogleTest)
gtest_discover_tests(ft_tests)
if(TARGET ft_gui_notifications_test)
  gtest_discover_tests(ft_gui_notifications_test)
endif()
if(TARGET ft_gui_backend_test)
  gtest_discover_tests(ft_gui_backend_test)
endif()
