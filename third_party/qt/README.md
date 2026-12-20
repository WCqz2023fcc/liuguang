# Qt 6

The optional GUI target (`FT_BUILD_GUI=ON`, executable `ft-gui`) uses Qt 6
Widgets and Qt Concurrent.

- Upstream: https://www.qt.io/ (source and binaries: https://download.qt.io/)
- License: GNU Lesser General Public License v3 (LGPLv3); see
  `LGPL-3.0.txt` in this directory.
- Integration: Qt 6 is linked dynamically. It is not vendored in this
  repository; install the Qt 6 development package (for example
  `qt6-base-dev` on Ubuntu) or point `CMAKE_PREFIX_PATH` at a Qt 6 SDK.
- Windows: use the MinGW-w64 Qt 6 SDK to match the project's MinGW toolchain.

Release distributions that include `ft-gui` must ship the LGPLv3 text, the Qt
copyright/license notices from the Qt distribution, and must keep Qt as
replaceable dynamic libraries. The actual release packaging step is still to
be implemented.
