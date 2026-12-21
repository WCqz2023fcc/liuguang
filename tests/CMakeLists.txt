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
  test_device_info.cpp
  test_device_info_service.cpp
  test_device_metrics.cpp
  test_device_metrics_service.cpp
  test_reboot.cpp
  test_reboot_service.cpp
  test_cli.cpp
  test_tool_locator.cpp
)
target_link_libraries(ft_tests PRIVATE ft_core ft_json GTest::gtest_main)
target_compile_definitions(ft_tests PRIVATE
  FT_BINARY="$<TARGET_FILE:ft>"
  FT_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)
target_compile_options(ft_tests PRIVATE ${FT_WARNINGS})
add_dependencies(ft_tests ft)

include(GoogleTest)
gtest_discover_tests(ft_tests)
