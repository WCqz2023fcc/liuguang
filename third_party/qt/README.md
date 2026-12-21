# Qt 6

The optional GUI target (`FT_BUILD_GUI=ON`, executable `ft-gui`) uses Qt 6
Quick, QML and Qt Concurrent. The presentation layer is QML (Qt Quick Controls
"Basic" style); no Qt Widgets and no WebView / WebEngine modules are used.

- Upstream: https://www.qt.io/ (source and binaries: https://download.qt.io/)
- License: GNU Lesser General Public License v3 (LGPLv3); see
  `LGPL-3.0.txt` in this directory.
- Integration: Qt 6 is linked dynamically. It is not vendored in this
  repository; install the Qt 6 development packages (for example
  `qt6-declarative-dev` plus the `qml6-module-qtquick`,
  `qml6-module-qtquick-controls`, `qml6-module-qtquick-layouts`,
  `qml6-module-qtquick-window` and `qml6-module-qtquick-dialogs` runtime
  modules on Ubuntu) or point `CMAKE_PREFIX_PATH` at a Qt 6 SDK.
- Windows: use the MinGW-w64 Qt 6 SDK to match the project's MinGW toolchain.

Release distributions that include `ft-gui` must ship the LGPLv3 text, the Qt
copyright/license notices from the Qt distribution, and must keep Qt as
replaceable dynamic libraries. They must also ship the QML modules the UI
imports. `scripts/package-linux.sh` and `scripts/package-windows.sh` produce
release archives under the gitignored `dist/` directory with those Qt runtime
libraries, QML modules and notices, together with bundled `adb`/`fastboot`.
The Linux package also records the Ubuntu Qt copyright files; the Windows
package includes the Qt SDK SPDX/SBOM license files.
