# ft — Android Flashing Tool

C++20 CLI core for calling `adb` / `fastboot` safely: device observation, state/selection,
`getvar`, guarded `flash`/`erase`, backup, verify and restore. The core is UI-independent and is
also linked by the Qt 6 Quick / QML GUI.

当前进度：M0–M9 已完成；M10 进行中。M9 已把 GUI 呈现层从 Qt Widgets 切换为
Qt Quick / QML；M10 第 1 项已完成——live 模式在 ADB `device` 状态的设备上通过
`adb shell` 采集内部存储、运行内存、电池与 CPU 频率。快捷重启入口、Windows Qt Quick
构建与发布打包待后续。完整测试与平台状态见 [docs/roadmap.md](docs/roadmap.md)。

## 使用

发布目标是 **单文件 / 一键包、开箱即用**。发布包会内置 `adb` / `fastboot`，或首次运行时自动
下载到用户缓存；普通用户无需安装、查找或手动下载 platform-tools。写入设备前仍必须阅读界面
上的风险提示并显式确认。

当前仓库尚未生成发布包；以下章节仅用于从源码构建和开发验证。

## 开发构建

### Linux CLI / 测试

```bash
cmake --preset debug && cmake --build --preset debug
ctest --preset debug
./scripts/ci.sh                 # 依次运行 debug/release/asan
```

### Windows x64 交叉构建（CLI）

```bash
cmake --preset windows-mingw
cmake --build --preset windows-mingw
./scripts/wine-smoke.sh         # 需要 wine64；只验证 CLI/进程层
```

完整的 GoogleTest 套件仍依赖 POSIX shell 测试夹具；Windows 使用专用冒烟测试。真实
adb/fastboot 的 USB 设备交互需要在 Windows 环境做真机验证。

### Linux Qt 6 Quick/QML GUI（M9）

需要 Qt 6 Quick / Qml / Concurrent 开发包和 QML 运行时模块（Ubuntu 可安装
`qt6-declarative-dev`、`qml6-module-qtquick`、`qml6-module-qtquick-controls`、
`qml6-module-qtquick-layouts`、`qml6-module-qtquick-window`、
`qml6-module-qtquick-dialogs`，或通过 `CMAKE_PREFIX_PATH` 指向 Qt 6 安装目录）：

```bash
cmake --preset gui
cmake --build --preset gui
./scripts/gui-smoke.sh          # offscreen 冒烟：devices/getvar/wait/指标采集 + demo 壳截图
./build/gui/ft-gui --demo       # 假数据壳：评审布局与主题，不调用 services
./build/gui/ft-gui              # 实时模式：调用 services 并使用真实设备

# 若 Qt 6 不在系统默认搜索路径：
cmake --preset gui -DCMAKE_PREFIX_PATH=/path/to/Qt/6.x/gcc_64
```

![ft Qt Quick/QML 壳界面（演示数据）](docs/images/m9-demo.png)

QML 界面通过 `qmlRegisterType` 注册的 C++ 后端（`AppBackend` / `DeviceListModel`）直接调用
`ft_core` 与 services；不链接 Qt Widgets，不使用 WebView / WebEngine。设备列表、getvar、wait 与
flash/erase/backup/verify/restore 入口齐全；写入设备的操作（flash/erase/restore）在预检后显示
目标、风险、镜像指纹，并要求勾选确认后才启用确认按钮。错误、忙碌进度、等待状态和设备切换均
有界面反馈。

live 模式选择 ADB 设备后，内部存储 / 运行内存 / 电池电量 / CPU 频率由
`DeviceMetricsService`（`adb shell`）实时采集并显示在资源区；Fastboot、未授权或没有 ADB
设备时显示“需 ADB 设备”等明确限制，不使用 demo 数据冒充 live 数据。当前仅“Fastboot”
快捷操作接入服务层，系统 / FastbootD / Recovery / EDL 仍给出限制提示（`--demo` 中模拟）。
Qt 6 采用 **LGPLv3 动态链接**；发布包必须附带 LGPLv3 文本与 Qt 声明，并保持可替换 Qt 动态库，
详见 [third_party/README.md](third_party/README.md)。

## 开发调试用的 platform-tools

以下内容仅用于从源码运行和测试。**发布包用户无需手动操作**：发布流程会内置 platform-tools，
或首次运行自动下载到缓存。

开发/源码运行时使用项目内固定位置：

```text
tools/platform-tools/
├── linux/    adb, fastboot, ...
├── windows/  adb.exe, fastboot.exe, ...
└── macos/    adb, fastboot, ...
```

该目录已写入 `.gitignore`，本地文件不会被提交。开发测试可获取官方最新版：

```bash
./scripts/fetch-platform-tools.sh            # 默认下载 linux、windows、macos
./scripts/fetch-platform-tools.sh linux      # 也可只下载当前平台
```

脚本使用 Google 官方地址并解压到上述目录：

- `https://dl.google.com/android/repository/platform-tools-latest-linux.zip`
- `https://dl.google.com/android/repository/platform-tools-latest-windows.zip`
- `https://dl.google.com/android/repository/platform-tools-latest-darwin.zip`

本次验证使用的是 **platform-tools 37.0.3**。对应的 zip SHA-256（`latest` 地址后续可能更新）：

```text
linux:   214548146cadb2ca3508143d8a1d4be4c59de5bb837253e3ede89ed74cf450d1
windows: 89d108360a3bf2924d3bea837239edaccc22fd6ff5befd3787c4348a9fe4f09d
darwin:  df21339b9371fef9b19264404338dc686f59a88a1dce634b963da344909001d6
```

### 源码运行时查找顺序

CLI/GUI 默认按以下顺序解析每个工具：

1. 显式参数 `--adb-path` / `--fastboot-path`（始终最高优先级）
2. 项目内 `tools/platform-tools/<host platform>/`（Linux / windows / macos）
3. 环境变量 `FT_PLATFORM_TOOLS_DIR` 指向的目录
4. `PATH` 中的 `adb` / `fastboot`

测试使用编译出的假工具，不依赖真实 platform-tools。真实设备验收需要自行准备开发用工具
并遵守设备安全提示；发布包会内置或自动获取，不需要用户执行这一步。

## 文档

- [总览](docs/overview.md)
- [架构](docs/architecture.md)
- [CLI 行为与退出码](docs/cli-core.md)
- [进程/命令层](docs/command-layer.md)
- [设备检测与状态机](docs/device-detection.md)
- [测试](docs/testing.md)
- [路线图与 GUI 评估](docs/roadmap.md)
