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
)
target_link_libraries(ft_tests PRIVATE ft_core GTest::gtest_main)
target_compile_options(ft_tests PRIVATE ${FT_WARNINGS})

include(GoogleTest)
gtest_discover_tests(ft_tests)
