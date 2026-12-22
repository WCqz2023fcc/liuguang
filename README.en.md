# 流光 Liuguang — Flashtool

[简体中文](README.md) | English

C++20 CLI core for calling `adb` / `fastboot` safely: device observation, state/selection,
`getvar`, guarded `flash`/`erase`, guarded `reboot`, backup, verify and restore. The core is
UI-independent and is also linked by the Qt 6 Quick / QML GUI.

The app is named **流光** (Liuguang / Flashtool). The CLI and GUI executables keep the
`ft` / `ft-gui` names; release packages, the window title, the Linux desktop entry, the
application icon and the About page use the Liuguang branding.

Current status: M0–M10 are complete, with additional ADB system and hardware details,
full-page sidebar navigation and a dark glass interface. M10 includes live device data
collection, quick reboot wired to the real services with confirmation (EDL is explicitly
unsupported), and native Linux plus Windows MinGW cross Qt Quick release builds and one-click
packages. Release packages bundle `adb`/`fastboot`, the Qt runtime and QML modules. Linux
real-device reboot checks passed; Windows cross-building, Wine CLI smoke and offscreen GUI
smoke passed, while native Windows GUI / USB testing is still marked as pending. There are
currently 289 POSIX tests.

## Download

[GitHub Releases](https://github.com/WCqz2023fcc/liuguang/releases) provides one-click Linux
x86_64 `tar.gz` and a Windows x86_64 single-file `.exe`; the current version is
[v0.1.0](https://github.com/WCqz2023fcc/liuguang/releases/tag/v0.1.0). The Windows exe
extracts to a temporary directory and starts the GUI, then cleans up when the GUI exits; the
Linux archive runs after extraction. Both bundle `adb` / `fastboot`, the Qt runtime and QML
modules.

## Usage

The release format is a **one-click package that works out of the box**. Release packages
bundle `adb` / `fastboot`, the Qt runtime and QML modules; users do not need to install,
locate or manually download platform-tools. Before writing to a device or rebooting, users
must still read the risk notice in the UI and confirm explicitly.

Running `./scripts/package-release.sh` creates the following under `dist/`:

```text
dist/liuguang-<version>-linux-x86_64.tar.gz
dist/liuguang-<version>-windows-x86_64.exe
```

Both release files contain the `ft` CLI, the Qt Quick GUI, bundled platform-tools, Qt runtime
and QML modules, and the `licenses/` license and notice files. The Windows release is a
single self-extracting exe; the Linux package additionally contains
`share/applications/liuguang.desktop` and 16/32/48/128/256/512 px Liuguang icons under
`share/icons/hicolor/`.

After extracting the Linux package, add its `bin/` directory to `PATH`, then install the
desktop entry if desired:

```bash
install -Dm644 share/applications/liuguang.desktop \
  ~/.local/share/applications/liuguang.desktop
cp -r share/icons/hicolor ~/.local/share/icons/
```

The desktop entry uses `Exec=ft-gui`, `Icon=liuguang` and `StartupWMClass=liuguang`.

## Release builds and packaging

Native Linux packaging requires Qt 6.5+ (including QtQuick.Effects; this environment uses
Qt 6.10.2):

```bash
cmake --preset release-gui
cmake --build --preset release-gui
./scripts/package-linux.sh
```

The Windows Qt Quick cross build and packaging need the Qt 6.10.2 Windows MinGW SDK, the
same-version Linux host Qt SDK, a `7z` command and `python3`. The Qt SDKs can be fetched
into the ignored `build/` directory with `aqtinstall`:

```bash
python3 -m venv build/aqt-venv
build/aqt-venv/bin/pip install aqtinstall
build/aqt-venv/bin/aqt install-qt windows desktop 6.10.2 win64_mingw -O build/qt6-mingw
build/aqt-venv/bin/aqt install-qt linux desktop 6.10.2 linux_gcc_64 -O build/qt6-host-linux
export QT_MINGW_DIR="$PWD/build/qt6-mingw/6.10.2/mingw_64"
export QT_HOST_DIR="$PWD/build/qt6-host-linux/6.10.2/gcc_64"
# If the MinGW compilers are not on PATH (the local toolchain is under build/mingw64/usr/bin):
export PATH="$PWD/build/mingw64/usr/bin:$PATH"
cmake --preset windows-gui
cmake --build --preset windows-gui
./scripts/package-windows.sh
```

`package-linux.sh` / `package-windows.sh` locate the SDK paths above automatically by default;
they can also be set explicitly with `QT_MINGW_DIR`, `QT_HOST_DIR` (Windows) or `QMAKE6`
(Linux). On Windows packaging, Wine runs `windeployqt.exe` to deploy Qt DLLs, plugins, QML
modules and the MinGW runtime. Both packaging scripts run a post-package smoke test: Linux
checks that the packaged `ft` resolves the bundled tools and runs the GUI smoke offscreen;
Windows checks `ft.exe`, the bundled tools path and an offscreen demo screenshot from
`ft-gui.exe` under Wine. Windows packaging then builds the single-file self-extracting exe
with `packaging/7zip/7zS.sfx` and stamps the Liuguang icon and version information with
`packaging/tools/rcedit-x64.exe`. It deploys the MinGW runtime DLLs from the compiler that
built the binaries instead of the older runtime copied by `windeployqt`, and validates all
local DLL imports with `scripts/check-windows-package-imports.py`.

Platform notes: the Linux release package is built on Ubuntu 26.04 with system Qt 6.10.2 and
bundles Qt and non-system runtime libraries; the host provides glibc, libstdc++/libgcc,
graphics drivers and X11/Wayland system libraries. The Windows package is cross-compiled on
Linux with MinGW-w64 GCC 13.1.0 (POSIX thread model), and `windeployqt` deploys the Qt DLLs.
**Native Windows GUI and real-device USB interaction still need to be verified on Windows**;
this cycle only ran CLI and offscreen GUI smoke tests under Wine.

## Development builds

### Linux CLI / tests

```bash
cmake --preset debug && cmake --build --preset debug
ctest --preset debug
./scripts/ci.sh                 # runs debug/release/asan in order
```

### Windows x64 cross build (CLI)

```bash
cmake --preset windows-mingw
cmake --build --preset windows-mingw
./scripts/wine-smoke.sh         # needs wine64; validates the CLI/process layer only
```

The Windows Qt Quick GUI cross build uses the `windows-gui` preset (see "Release builds and
packaging"). The full GoogleTest suite still relies on POSIX shell test fixtures; Windows
uses dedicated smoke tests. Real adb/fastboot USB device interaction needs to be verified in
a Windows environment.

### Linux Qt 6 Quick/QML GUI (M9)

Requires Qt 6.5+ (Qt Quick / Qml / Concurrent and `QtQuick.Effects` / MultiEffect). The apt
Qt 6.4 in Ubuntu 24.04 does not include MultiEffect; this project's CI installs the Qt 6.10.2
host SDK with `aqtinstall`. If the system Qt is older than 6.5, install the SDK first (if the
system Qt already meets the requirement, skip to configuration):

```bash
python3 -m venv build/aqt-venv
build/aqt-venv/bin/pip install aqtinstall
build/aqt-venv/bin/aqt install-qt linux desktop 6.10.2 linux_gcc_64 -O build/qt6-host-linux
```

```bash
# When system Qt is already 6.5+:
cmake --preset gui
# Or use the Qt 6.10.2 SDK installed above:
# cmake --preset gui -DCMAKE_PREFIX_PATH="$PWD/build/qt6-host-linux/6.10.2/gcc_64"

cmake --build --preset gui
./scripts/gui-smoke.sh          # offscreen smoke: devices/getvar/wait/metrics/device info/quick reboot + demo screenshot
./build/gui/ft-gui --demo       # demo shell: review layout and theme without calling services
./build/gui/ft-gui              # live mode: calls services and uses real devices

# Point at another Qt 6.5+ installation:
cmake --preset gui -DCMAKE_PREFIX_PATH=/path/to/Qt/6.5/gcc_64
```

The Linux Release GUI preset corresponding to a release build is `release-gui`; see
"Release builds and packaging" above.

![Liuguang Qt Quick/QML GUI (demo data, dark glass)](docs/images/m9-demo.png)

The QML interface calls `ft_core` and the services directly through the C++ backend
registered with `qmlRegisterType` (`AppBackend` / `DeviceListModel`); it does not link Qt
Widgets and does not use WebView / WebEngine. Device listing, getvar, wait, and
flash/erase/reboot/backup/verify/restore entry points are all present. Operations that write
to the device (flash/erase/restore) show the target, risks and image fingerprint after
preflight, and only enable the confirm button after the confirmation checkbox is selected;
reboot operations also preflight and require confirmation. Errors, busy progress, wait state
and device switching all have UI feedback.

The sidebar entries for flash/erase/backup/verify/restore, Fastboot variables, wait for
device, runtime log and About switch the full main-area page through a `Loader`, and the
sidebar selection follows the current page; risk confirmation and message dialogs remain
popups. System and hardware details are filled by `DeviceInfoService` through read-only
`adb shell getprop`, `wm size`, `uname -r` and `getenforce`. The interface uses a dark glass
theme: the sidebar and main cards use translucent deep blue (`Theme.card` opacity about 0.42,
`Theme.sidebar` about 0.46) with cached background blur (`ShaderEffectSource` +
`MultiEffect`, `blurMax: 26`); borders are `rgba(255,255,255,0.15)`, text is white/light blue,
and page headings over the background have a translucent dark backing. The background image
still fills the window and the blue accent is preserved; `QtQuick.Effects` requires Qt 6.5+.
Offscreen `QT_QUICK_BACKEND=software` does not render shader blur; the desktop hardware scene
graph (OpenGL/Vulkan) shows the frosted glass. The window title, Qt window icon and interface
branding all use Liuguang; icon masters live in `assets/icons/` as 16/32/48/128/256/512 px
PNGs plus the Windows `liuguang.ico`.

The About page lists the project author 袙褬 and a GitHub link, the technology stack and
open-source acknowledgements, sponsorship support (Alipay and WeChat payment QR codes and a
donor list), the version and LGPLv3 / MIT / NOTICE license entries. License entries prefer
files inside the release package's `licenses/` directory; source builds fall back to the
corresponding files under `third_party/` and `packaging/`.

![Liuguang About page (demo data)](docs/images/liuguang-about.png)

In live mode, after selecting an ADB device, internal storage / memory / battery level / CPU
frequency are collected in real time by `DeviceMetricsService` (`adb shell`) and shown in
the resources area; system and hardware details are collected by `DeviceInfoService` for
brand, Android version, SoC, architecture, resolution, unlock/slot, build, SELinux and
Bootloader state. Fastboot, unauthorized devices or no ADB device show explicit limits such
as "Need an ADB device" instead of using demo data to impersonate live data. Quick actions
are wired to the real services: system / Recovery use `adb reboot ...`, Fastboot continues to
use `DeviceService::enter_fastboot`, and FastbootD uses `fastboot reboot fastboot` and
requires the device to already be in fastboot state; before execution the device state and
single selected device are checked and a risk confirmation is shown. EDL (9008) differs by
device model and SoC and is explicitly unsupported; it is never pretended to execute (even
`--demo` only shows a notice). Other reboot targets are simulated after confirmation in
`--demo`. Qt 6 is used under **LGPLv3 with dynamic linking**; release packages must include
the LGPLv3 text and Qt notices and keep Qt as replaceable dynamic libraries. See
[third_party/README.md](third_party/README.md) for details.

## platform-tools for development and debugging

The following is only for running and testing from source. **Release package users do not
need to do anything manually**: release packages already bundle platform-tools.

Development/source runs use the fixed project-local directory:

```text
tools/platform-tools/
├── linux/    adb, fastboot, ...
├── windows/  adb.exe, fastboot.exe, ...
└── macos/    adb, fastboot, ...
```

This directory is in `.gitignore`; local files are not committed. For development and
testing, the latest official version can be fetched with:

```bash
./scripts/fetch-platform-tools.sh            # downloads linux, windows and macos by default
./scripts/fetch-platform-tools.sh linux      # or fetch only the current platform
```

The script uses the official Google URLs and extracts to the directories above:

- `https://dl.google.com/android/repository/platform-tools-latest-linux.zip`
- `https://dl.google.com/android/repository/platform-tools-latest-windows.zip`
- `https://dl.google.com/android/repository/platform-tools-latest-darwin.zip`

This validation used **platform-tools 37.0.3**. The corresponding zip SHA-256 values (the
`latest` URLs may update later):

```text
linux:   214548146cadb2ca3508143d8a1d4be4c59de5bb837253e3ede89ed74cf450d1
windows: 89d108360a3bf2924d3bea837239edaccc22fd6ff5befd3787c4348a9fe4f09d
darwin:  df21339b9371fef9b19264404338dc686f59a88a1dce634b963da344909001d6
```

### Tool lookup order in source builds

CLI and GUI resolve each tool in the following order by default:

1. Explicit `--adb-path` / `--fastboot-path` arguments (always highest priority)
2. Project-local `tools/platform-tools/<host platform>/` (Linux / windows / macos)
3. Directory pointed to by the `FT_PLATFORM_TOOLS_DIR` environment variable
4. `adb` / `fastboot` on `PATH`

Tests use compiled fake tools and do not depend on real platform-tools. Real-device
acceptance requires preparing development tools separately and following device safety
notices; release packages bundle platform-tools so users do not need this step. Tools inside
release packages live under the same relative `tools/platform-tools/<platform>/` path, so the
runtime lookup order stays unchanged.
