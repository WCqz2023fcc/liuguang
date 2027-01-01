# 流光 Liuguang — Flashtool

[English](README.en.md) | 简体中文

C++20 CLI core for calling `adb` / `fastboot` safely: device observation, state/selection,
`getvar`, guarded `flash`/`erase`, guarded `reboot`, backup, verify and restore. The core is
UI-independent and is also linked by the Qt 6 Quick / QML GUI.

应用名为 **流光**（英文名 Liuguang / Flashtool），CLI 与 GUI 可执行文件仍沿用
`ft` / `ft-gui` 名称；发布包、窗口标题、Linux desktop 入口、应用图标与关于页使用流光品牌。

当前进度：M0–M10 已完成，并补充了 ADB 系统与硬件详情、侧栏整页导航、深色玻璃界面、
AI 助手（DSH 嵌入、官方限额 API/自定义 BYOK、7 个本地工具与确认）、设备档案、刷机配方、
失败诊断包与 3+4+5 云端分享。v0.2.0 发布包已内置自包含 Node.js + DSH 运行时
（Linux `node`、Windows `node.exe`）、干净的 AI profile 模板与提示词插件；默认官方
来源为 HTTPS `https://8.133.162.243.sslip.io/v1`，每日使用需先在 AI 设置中登录 GitHub。
发布包同时内置 `adb`/`fastboot`、Qt 运行库与 QML 模块；AI 发起的刷写与设备模式等待为
实验性功能，欢迎在 Issue 中反馈。Windows 真机 GUI / USB 验证仍待完成。当前 POSIX
测试 **456** 项，另有 Qt 通知/Toast 测试 **15** 项、后端集成测试 **24** 项。

## 下载

[GitHub Releases](https://github.com/WCqz2023fcc/liuguang/releases) 提供 Linux x86_64
`tar.gz` 与 Windows x86_64 单文件 `.exe`，当前版本为
[v0.2.0](https://github.com/WCqz2023fcc/liuguang/releases/tag/v0.2.0)。Windows 版文件名为
`流光工具箱v0.2.0.exe`，双击后会解压到临时目录并启动 GUI，退出后自动清理；Linux 版解压
后运行。两者都内置 `adb` / `fastboot`、Qt 运行库与 QML 模块，以及自包含的 AI 运行时
（Node.js + DSH）、干净 AI profile 模板与提示词插件。

## 使用

发布形态是 **一键包、开箱即用**。发布包内置 `adb` / `fastboot`、Qt 运行库、QML 模块与
AI 运行时；普通用户无需安装、查找或手动下载 platform-tools，也无需另装 Node.js/DSH。
界面仍保留风险提示与预检；确认框只在
两类场景出现：AI 助手发起的操作（普通写操作单击确认，刷入/擦除高风险同样单击“确认”并保留风险等级与警告），
以及刷机配方开始回放前的一次确认（高风险配方同样单击“确认”并保留风险等级与警告）。直接刷写/擦除/备份/
校验/恢复/重启/模式切换在预检后直接执行。命令行 `ft` 的确认规则（`--yes-i-know`/交互确认、
确认令牌与 `SafetyRefused`）保持不变。

执行 `./scripts/package-release.sh` 会在 `dist/` 生成：

```text
dist/liuguang-<version>-linux-x86_64.tar.gz
dist/流光工具箱v<version>.exe
```

两个发布文件都包含 CLI `ft`、Qt Quick GUI、内置 platform-tools、Qt 运行库/QML 模块、
`ai/dsh-runtime`、`ai/dsh-home`、提示词插件以及 `licenses/` 许可证和 notices。
Windows 版是单文件自解压 exe；Linux 包另外包含
`share/applications/liuguang.desktop` 和 `share/icons/hicolor/` 下 16/32/48/128/256/512 px
的流光图标。

Linux 包解压后如需桌面入口，把包的 `bin/` 加入 `PATH`，再执行：

```bash
install -Dm644 share/applications/liuguang.desktop \
  ~/.local/share/applications/liuguang.desktop
cp -r share/icons/hicolor ~/.local/share/icons/
```

desktop 文件使用 `Exec=ft-gui`、`Icon=liuguang` 与 `StartupWMClass=liuguang`。

## 发布构建与打包

Linux 原生打包需要 Qt 6.5+（含 QtQuick.Effects；本环境为 Qt 6.10.2）：

```bash
./scripts/build-ai-runtime.sh linux   # 下载官方 Node.js 并安装 DSH 依赖到 build/ai-runtime/linux
cmake --preset release-gui
cmake --build --preset release-gui
./scripts/package-linux.sh
```

Windows Qt Quick 交叉构建与打包需要 Qt 6.10.2 的 Windows MinGW SDK、同版本 Linux
主机 Qt SDK、`7z` 命令和 `python3`。可用 `aqtinstall` 获取 Qt SDK 到被忽略的 `build/` 下：

```bash
python3 -m venv build/aqt-venv
build/aqt-venv/bin/pip install aqtinstall
build/aqt-venv/bin/aqt install-qt windows desktop 6.10.2 win64_mingw -O build/qt6-mingw
build/aqt-venv/bin/aqt install-qt linux desktop 6.10.2 linux_gcc_64 -O build/qt6-host-linux
export QT_MINGW_DIR="$PWD/build/qt6-mingw/6.10.2/mingw_64"
export QT_HOST_DIR="$PWD/build/qt6-host-linux/6.10.2/gcc_64"
# 若 MinGW 编译器不在 PATH 中（本项目本地工具链位于 build/mingw64/usr/bin）：
export PATH="$PWD/build/mingw64/usr/bin:$PATH"
./scripts/build-ai-runtime.sh windows  # Windows 版 node.exe + DSH 依赖
cmake --preset windows-gui
cmake --build --preset windows-gui
./scripts/package-windows.sh
```

`package-linux.sh` / `package-windows.sh` 会自动查找上述默认 SDK 路径；也可用
`QT_MINGW_DIR`、`QT_HOST_DIR`（Windows）或 `QMAKE6`（Linux）显式指定。Windows 打包在
Wine 下调用 `windeployqt.exe` 部署 Qt DLL、插件、QML 模块与 MinGW 运行库。打包脚本会
把 AI 运行时放入 `ai/dsh-runtime`（Windows 包为 `node.exe` + DSH），并生成干净
`ai/dsh-home` profile 模板（含提示词插件，不含设置、API Key 或设备 token）。
两个打包脚本都会执行打包后冒烟：Linux 验证包内 `ft` 解析到内置 tools、打包的
`node`/DSH 可启动，并用 offscreen 平台运行 GUI 冒烟；Windows 在 Wine 下验证 `ft.exe`、
内置 tools 路径、`ft-gui.exe` 的 offscreen demo 截图以及 Windows `node.exe`/DSH 可启动。
Windows 打包还会用 `packaging/7zip/7zS.sfx` 生成单文件自解压 exe，并用
`packaging/tools/rcedit-x64.exe` 写入流光图标与版本信息。打包会使用与构建一致的 MinGW
运行时 DLL（覆盖 `windeployqt` 自带的旧运行时），并用
`scripts/check-windows-package-imports.py` 校验所有本地 DLL 的导入符号。

平台说明：Linux 发布包在 Ubuntu 26.04 + 系统 Qt 6.10.2 上构建，包内携带 Qt 与非系统
运行库，glibc、libstdc++/libgcc、显卡驱动及 X11/Wayland 系统库由宿主提供。Windows 包
在 Linux 上使用 MinGW-w64 GCC 13.1.0（POSIX 线程模型）交叉编译，Qt DLL 由 windeployqt
部署；**Windows 原生 GUI 与真机 USB 交互仍需在 Windows 环境验证**，本轮只在 Wine 下
完成 CLI 与 offscreen GUI 冒烟。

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

Windows Qt Quick GUI 的交叉构建使用 `windows-gui` preset（见“发布构建与打包”）。完整
的 GoogleTest 套件仍依赖 POSIX shell 测试夹具；Windows 使用专用冒烟测试。真实
adb/fastboot 的 USB 设备交互需要在 Windows 环境做真机验证。

### Linux Qt 6 Quick/QML GUI（M9）

需要 Qt 6.5+（Qt Quick / Qml / Concurrent 与 `QtQuick.Effects` / MultiEffect）。Ubuntu
24.04 的 apt Qt 6.4 不包含 MultiEffect；本项目 CI 使用 `aqtinstall` 安装 Qt 6.10.2
主机 SDK。若系统 Qt 低于 6.5，可先安装 SDK（若系统 Qt 已满足，可直接跳到配置）：

```bash
python3 -m venv build/aqt-venv
build/aqt-venv/bin/pip install aqtinstall
build/aqt-venv/bin/aqt install-qt linux desktop 6.10.2 linux_gcc_64 -O build/qt6-host-linux
```

```bash
# 系统 Qt 已为 6.5+ 时：
cmake --preset gui
# 或使用上面安装的 Qt 6.10.2 SDK：
# cmake --preset gui -DCMAKE_PREFIX_PATH="$PWD/build/qt6-host-linux/6.10.2/gcc_64"

cmake --build --preset gui
./scripts/gui-smoke.sh          # offscreen 冒烟：devices/getvar/wait/指标/设备详情/直接快捷重启 + demo 壳截图
./scripts/ai-action-smoke.sh    # 真实 DSH + mock 模型：AI 普通写操作单击确认、取消不执行、高风险单击“确认”
./scripts/recipe-replay-smoke.sh # Xvfb + 假设备：SHA-256 警告/Toast、回放前一次确认与跨模式回放
./build/debug/tests/ft_gui_notifications_test   # 胶囊与 Toast 状态测试（需 debug 测试构建找到 Qt 6）
./build/debug/tests/ft_gui_backend_test         # 后端集成测试（需 Qt 6 Gui/Concurrent）
./build/gui/ft-gui --demo       # 假数据壳：评审布局与主题，不调用 services
./build/gui/ft-gui              # 实时模式：调用 services 并使用真实设备

# 指向其它 Qt 6.5+ 安装目录：
cmake --preset gui -DCMAKE_PREFIX_PATH=/path/to/Qt/6.5/gcc_64
```

与发布态对应的 Linux Release GUI preset 是 `release-gui`；发布打包见上文。

![流光 Qt Quick/QML 界面（演示数据，深色毛玻璃）](docs/images/m9-demo.png)

QML 界面通过 `qmlRegisterType` 注册的 C++ 后端（`AppBackend` / `DeviceListModel`）直接调用
`ft_core` 与 services；不链接 Qt Widgets，不使用 WebView / WebEngine。设备列表、getvar、wait 与
flash/erase/reboot/backup/verify/restore 入口齐全；直接刷写/擦除/备份/校验/恢复/重启与模式切换在
服务层预检后直接执行，不再弹出风险确认框（服务层仍保留确认令牌与写前复核，CLI 行为不变）。
AI 助手发起的操作保留确认弹窗：普通写操作单击确认，刷入/擦除高风险同样单击“确认”并保留风险等级与警告
（不再勾选风险说明）；刷机配方只在开始回放前确认一次。错误、顶部非模态任务胶囊、底部
橙色 Toast 警告（配方文件 SHA-256 不一致、直接刷写镜像指纹漂移）、等待状态和设备切换
均有界面反馈；首页设备接入/断开使用淡入滑动过渡。

设备详情与 AI 上下文快照按连接模式隔离：ADB ↔ Fastboot/FastbootD 切换时旧模式字段立即失效，
只保留序列号与已确认的机型/代号缓存，其余字段显示“读取中”并重新查询；ADB 的构建/安卓版本/
槽位不会泄漏到 Fastboot 快照。顶部任务胶囊与右下角 Toast 分离：胶囊显示耗时任务的进行中/
成功/失败，Toast 显示非模态警告（约 6 秒自动收起、可手动关闭），都不阻塞页面操作。

侧栏的刷写/擦除/备份/校验/恢复/Fastboot 变量/等待设备/运行日志/关于入口在主区域切换
完整页面（Loader），侧栏选中态随页面变化；模态弹窗只用于 AI/配方回放确认与消息提示，
耗时任务的进度与结果显示在顶部非模态胶囊，警告显示在右下角非模态 Toast。系统与硬件详情由
`DeviceInfoService` 通过只读 `adb shell getprop`、`wm size`、`uname -r`、`getenforce`
填充。界面采用深色玻璃主题：侧栏与主区卡片使用半透明深蓝（`Theme.card` 不透明度约 0.42、
`Theme.sidebar` 约 0.46）与缓存的背景模糊（`ShaderEffectSource` + `MultiEffect`，
`blurMax: 26`）；边框为 `rgba(255,255,255,0.15)`，文字为白色/浅蓝，叠在背景上的页面标题
带半透明深色底。背景图仍铺满、蓝色主色保留；`QtQuick.Effects` 需要 Qt 6.5+。离屏
`QT_QUICK_BACKEND=software` 不渲染 shader 模糊，桌面硬件场景图（OpenGL/Vulkan）显示毛玻璃。
窗口标题、Qt 窗口图标与界面标识均使用流光品牌：图标母版在 `assets/icons/`，包含
16/32/48/128/256/512 px PNG 与 Windows `liuguang.ico`。

关于页列出项目作者 袙褬 与 GitHub 链接、技术栈与开源致谢、赞助支持（支付宝与微信收款码、
捐赠名单）、版本以及 LGPLv3 / MIT / NOTICE 许可证入口。许可证入口优先打开发布包
`licenses/` 中的文件，源码构建会回退到 `third_party/` 与 `packaging/` 下的对应文件。

![流光关于页（演示数据）](docs/images/liuguang-about.png)

### AI 助手、设备档案与刷机配方

侧栏提供“AI 助手”“设备档案”“刷机配方”；AI 设置已合并为 AI 助手右上角齿轮打开的同窗口设置面板（左侧分类 + 右侧表单），分类含账号与额度、API 来源与模型、权限等级、提示词插件、插件、用量与运行时状态，首次未配置显示引导。AI 助手默认使用“流光限额 API（官方）”
（设备注册、模型/额度、GitHub 登录），也可切换自定义 BYOK；模型只能看到流光的 7 个本地
工具，动作必须经 `AiRiskDialog` 确认（所有动作单击“确认”，`liuguang_flash`/`liuguang_erase`
高风险保留风险等级与警告）。AI 助手设置面板提供标准/扩展/完全权限三档文件访问，完全权限切换需
二次确认；设置面板“插件”分类列出内嵌 profile 的 DSH 插件（名称/版本/说明/启用状态），
支持提示词插件等启用/禁用和从本地解压目录导入，插件管理失败不影响 AI 助手启动。设备档案页保存本地设备病历本（可筛选、导入导出、复制打码分享卡、生成脱敏诊断包
并可选上传换取回执码）；刷机配方页支持录制、校验预演与回放：回放前解析文件并复用 SHA-256
匹配的已记录路径，可在预演中为单个文件重新选择本机文件（仅影响本次回放，不改写配方 JSON）；
与配方记录 SHA-256 不一致只显示橙色非模态 Toast 警告、不阻止回放，文件缺失/不可读则报错
并要求重新选择；开始回放前只确认一次（显示设备/机型/槽位/步骤/文件/风险，高风险配方同样单击
“确认”），回放按序列号等待设备并在 ADB/Fastboot/FastbootD 间自动切换（需要 Fastboot 的
步骤会自动重启进入），仅在设备序列号变化（含预演后切换选择）或等待超时失败（确认与回放期间
设备选择被锁定），不再逐步确认。云端分享
支持配方上传/列表/按分享码导入/删除与诊断包上传/按回执码取回（0.2.0 客户端已接入）。
发布包已自带自包含 Node.js + DSH 运行时和干净的 `ai/dsh-home` 模板，首次使用时自动
初始化到用户数据目录；官方来源默认使用 HTTPS 地址，未登录 GitHub 时发送框禁用，登录
后自动解锁。

live 模式选择 ADB 设备后，内部存储 / 运行内存 / 电池电量 / CPU 频率由
`DeviceMetricsService`（`adb shell`）实时采集并显示在资源区；系统与硬件详情由
`DeviceInfoService` 采集品牌、安卓版本、SoC、架构、分辨率、解锁/槽位、构建、SELinux 与
Bootloader 状态。Fastboot、未授权或没有 ADB 设备时显示“需 ADB 设备”等明确限制，不使用
demo 数据冒充 live 数据。快捷操作已接入真实
服务：系统 / Recovery / FastbootD 使用 `adb reboot ...` 或 `fastboot reboot ...`（按设备当前是
ADB 还是 Fastboot 选择），Fastboot 继续使用 `DeviceService::enter_fastboot`；执行前会检查设备
状态与唯一选中设备，预检通过后直接执行（不再弹确认框）。EDL（9008）入口因机型和 SoC 而异，
本工具明确不支持，不会假装执行（`--demo` 中也只给出提示）；其他重启在 `--demo` 中直接模拟完成。
Qt 6 采用 **LGPLv3 动态链接**；发布包必须附带 LGPLv3 文本与 Qt 声明，并保持可替换 Qt 动态库，
详见 [third_party/README.md](third_party/README.md)。

## 开发调试用的 platform-tools

以下内容仅用于从源码运行和测试。**发布包用户无需手动操作**：发布包已经内置 platform-tools。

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
并遵守设备安全提示；发布包内置 platform-tools，不需要用户执行这一步。发布包内的工具放在
同样的 `tools/platform-tools/<platform>/` 相对路径，因此运行时查找顺序保持不变。
