# Windows-only smoke executables. They are built by the MinGW cross preset and
# executed through Wine by scripts/wine-smoke.sh.

add_executable(ft_windows_smoke platform_smoke.cpp)
target_link_libraries(ft_windows_smoke PRIVATE ft_core)
target_compile_options(ft_windows_smoke PRIVATE ${FT_WARNINGS})

add_executable(ft_fake_adb fake_tool.cpp)
target_compile_definitions(ft_fake_adb PRIVATE FT_FAKE_ROLE="adb")
target_compile_options(ft_fake_adb PRIVATE ${FT_WARNINGS})

add_executable(ft_fake_fastboot fake_tool.cpp)
target_compile_definitions(ft_fake_fastboot PRIVATE FT_FAKE_ROLE="fastboot")
target_compile_options(ft_fake_fastboot PRIVATE ${FT_WARNINGS})
