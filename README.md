# ft — Android Flashing Tool

C++20 CLI core for calling `adb` / `fastboot` safely: device observation, state/selection,
`getvar`, guarded `flash`/`erase`, backup, verify and restore. The core is UI-independent so a
GUI can be added later (see [docs/roadmap.md](docs/roadmap.md)).

当前进度：M0–M6 已完成；M7（Windows / MinGW-w64）实现与 Wine 冒烟已完成，等待再次验收确认。Phase 4 GUI 预研已完成（推荐 Qt 6），尚未实现，等待选型确认。完整测试与平台状态见文档。

## 构建

Linux（debug / release / asan）：

```bash
cmake --preset debug && cmake --build --preset debug
ctest --preset debug
./scripts/ci.sh                 # 依次运行 debug/release/asan
```

Windows x64 交叉构建（需要 MinGW-w64）：

```bash
cmake --preset windows-mingw
cmake --build --preset windows-mingw
./scripts/wine-smoke.sh         # 需要 wine64；只验证 CLI/进程层
```

完整的 GoogleTest 套件仍依赖 POSIX shell 测试夹具；Windows 使用专用冒烟测试。真实 adb/fastboot 的
USB 设备交互需要在 Windows 环境做真机验证。

## Platform-tools

平台工具不在仓库中，也不随构建产物分发。项目使用固定位置：

```text
tools/platform-tools/
├── linux/    adb, fastboot, ...
├── windows/  adb.exe, fastboot.exe, ...
└── macos/    adb, fastboot, ...
```

该目录已写入 `.gitignore`，本地下载的文件不会被提交。获取官方最新版：

```bash
./scripts/fetch-platform-tools.sh            # 默认下载 linux、windows、macos
./scripts/fetch-platform-tools.sh linux      # 也可只下载当前平台
```

脚本使用以下 Google 官方地址并解压到上述目录：

- `https://dl.google.com/android/repository/platform-tools-latest-linux.zip`
- `https://dl.google.com/android/repository/platform-tools-latest-windows.zip`
- `https://dl.google.com/android/repository/platform-tools-latest-darwin.zip`

本次验证使用的是 **platform-tools 37.0.3**。对应的 zip SHA-256（`latest` 地址后续可能更新）：

```text
linux:   214548146cadb2ca3508143d8a1d4be4c59de5bb837253e3ede89ed74cf450d1
windows: 89d108360a3bf2924d3bea837239edaccc22fd6ff5befd3787c4348a9fe4f09d
darwin:  df21339b9371fef9b19264404338dc686f59a88a1dce634b963da344909001d6
```

也可以手工下载并解压，或直接把 `adb`/`fastboot` 安装到 `PATH`。

### 工具查找顺序

CLI 默认按以下顺序解析每个工具：

1. 显式参数 `--adb-path` / `--fastboot-path`（始终最高优先级）
2. 项目内 `tools/platform-tools/<host platform>/`（Linux / windows / macos）
3. 环境变量 `FT_PLATFORM_TOOLS_DIR` 指向的目录
4. `PATH` 中的 `adb` / `fastboot`

因此用户既可以自备 platform-tools 后使用项目内目录，也可以不改代码直接通过 `--adb-path`、
`FT_PLATFORM_TOOLS_DIR` 或系统 `PATH` 指定自己的版本。测试使用编译出的假工具，不依赖真实
platform-tools；真实设备验收需要自行准备并遵守设备安全提示。

## 文档

- [总览](docs/overview.md)
- [架构](docs/architecture.md)
- [CLI 行为与退出码](docs/cli-core.md)
- [进程/命令层](docs/command-layer.md)
- [设备检测与状态机](docs/device-detection.md)
- [测试](docs/testing.md)
- [路线图与 GUI 预研](docs/roadmap.md)
