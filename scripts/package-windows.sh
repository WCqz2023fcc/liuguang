#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_WINDOWS_GUI_BUILD_DIR:-${root}/build/windows-gui}"
dist_root="${FT_DIST_DIR:-${root}/dist}"
skip_build="${FT_SKIP_BUILD:-0}"

qt_dir="${QT_MINGW_DIR:-}"
if [[ -z "${qt_dir}" ]]; then
  qt_dir="$(find "${root}/build/qt6-mingw" -maxdepth 3 -type d -name mingw_64 2>/dev/null |
    sort | tail -n 1 || true)"
fi
if [[ -z "${qt_dir}" || ! -d "${qt_dir}" ]]; then
  echo "package-windows: Qt MinGW SDK not found; set QT_MINGW_DIR" >&2
  exit 1
fi
qt_dir="$(cd "${qt_dir}" && pwd)"

host_qt="${QT_HOST_DIR:-}"
if [[ -z "${host_qt}" ]]; then
  host_qt="$(find "${root}/build/qt6-host-linux" -maxdepth 3 -type d -name gcc_64 \
    2>/dev/null | sort | tail -n 1 || true)"
fi
if [[ -z "${host_qt}" || ! -d "${host_qt}" ]]; then
  echo "package-windows: Qt Linux host SDK not found; set QT_HOST_DIR" >&2
  exit 1
fi
host_qt="$(cd "${host_qt}" && pwd)"

windeployqt="${qt_dir}/bin/windeployqt.exe"
if [[ ! -f "${windeployqt}" ]]; then
  echo "package-windows: ${windeployqt} is missing" >&2
  exit 1
fi

tools_dir="${root}/tools/platform-tools/windows"
for file in adb.exe fastboot.exe AdbWinApi.dll AdbWinUsbApi.dll NOTICE.txt source.properties; do
  if [[ ! -f "${tools_dir}/${file}" ]]; then
    echo "package-windows: missing bundled tool input ${tools_dir}/${file}" >&2
    echo "package-windows: run ./scripts/fetch-platform-tools.sh windows first" >&2
    exit 1
  fi
done

if [[ "${skip_build}" != "1" ]]; then
  if ! command -v x86_64-w64-mingw32-g++-posix >/dev/null 2>&1 &&
     ! command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1; then
    if [[ -d "${root}/build/mingw64/usr/bin" ]]; then
      export PATH="${root}/build/mingw64/usr/bin:${PATH}"
    fi
  fi
  export QT_MINGW_DIR="${qt_dir}"
  export QT_HOST_DIR="${host_qt}"
  cmake --preset windows-gui
  cmake --build --preset windows-gui
fi

for binary in ft.exe ft-gui.exe; do
  if [[ ! -f "${build_dir}/${binary}" ]]; then
    echo "package-windows: ${build_dir}/${binary} is missing; build windows-gui first" >&2
    exit 1
  fi
done

mingw_cxx=""
if [[ -f "${build_dir}/CMakeCache.txt" ]]; then
  mingw_cxx="$(sed -n 's/^CMAKE_CXX_COMPILER:FILEPATH=//p' \
    "${build_dir}/CMakeCache.txt" | head -n 1)"
fi
if [[ -z "${mingw_cxx}" || ! -x "${mingw_cxx}" ]]; then
  mingw_cxx="$(command -v x86_64-w64-mingw32-g++-posix ||
    command -v x86_64-w64-mingw32-g++ || true)"
fi
if [[ -z "${mingw_cxx}" || ! -x "${mingw_cxx}" ]]; then
  echo "package-windows: MinGW C++ compiler not found; cannot locate the matching compiler runtime" >&2
  exit 1
fi

version="$(sed -n 's/^project(ft VERSION \([^ ]*\).*/\1/p' "${root}/CMakeLists.txt" | head -n 1)"
if [[ -z "${version}" ]]; then
  echo "package-windows: could not read the project version" >&2
  exit 1
fi
ai_runtime_dir="${FT_AI_RUNTIME_DIR:-${root}/build/ai-runtime/windows}"
if [[ ! -x "${ai_runtime_dir}/node.exe" ||
      ! -f "${ai_runtime_dir}/dsh/lib/bin.js" ]]; then
  echo "package-windows: complete Windows AI runtime not found at ${ai_runtime_dir}" >&2
  echo "package-windows: run ./scripts/build-ai-runtime.sh windows first" >&2
  exit 1
fi
qt_version="$(sed -n 's/^QT_VERSION = //p' "${qt_dir}/mkspecs/qconfig.pri" | head -n 1)"
qt_version="${qt_version:-6.10.2}"
platform_tools_version="$(sed -n 's/^Pkg.Revision=//p' "${tools_dir}/source.properties" | head -n 1)"
platform_tools_version="${platform_tools_version:-unknown}"

if ! command -v 7z >/dev/null 2>&1; then
  echo "package-windows: 7z not found; install 7-Zip or p7zip to build the single-file exe" >&2
  exit 1
fi
sfx_stub="${root}/packaging/7zip/7zS.sfx"
sfx_config="${root}/packaging/windows-sfx.txt"
rcedit="${root}/packaging/tools/rcedit-x64.exe"
icon="${root}/assets/icons/liuguang.ico"
for input_file in "${sfx_stub}" "${sfx_config}" "${rcedit}" "${icon}"; do
  if [[ ! -f "${input_file}" ]]; then
    echo "package-windows: missing packaging input ${input_file}" >&2
    exit 1
  fi
done

package_name="liuguang-${version}-windows-x86_64"
package_dir="${dist_root}/${package_name}"
archive_name="流光工具箱v${version}.exe"
archive="${dist_root}/${archive_name}"

case "${package_dir}" in
  "${dist_root}"/liuguang-*-windows-x86_64) ;;
  *)
    echo "package-windows: refusing to remove unexpected staging path ${package_dir}" >&2
    exit 1
    ;;
esac

mkdir -p "${dist_root}"
rm -rf -- "${package_dir}"
mkdir -p \
  "${package_dir}/tools/platform-tools/windows" \
  "${package_dir}/licenses/qt-distribution"

install -m 0644 "${build_dir}/ft.exe" "${package_dir}/ft.exe"
install -m 0644 "${build_dir}/ft-gui.exe" "${package_dir}/ft-gui.exe"
mkdir -p "${package_dir}/plugins"
cp -a "${root}/plugins/liuguang-assistant-prompt" \
  "${package_dir}/plugins/liuguang-dsh-assistant-prompt"
"${root}/scripts/stage-ai-package.sh" \
  "${package_dir}/ai" "${ai_runtime_dir}"

for file in adb.exe fastboot.exe AdbWinApi.dll AdbWinUsbApi.dll NOTICE.txt source.properties; do
  install -m 0644 "${tools_dir}/${file}" "${package_dir}/tools/platform-tools/windows/${file}"
done

wine_bin="${WINE:-}"
if [[ -z "${wine_bin}" ]]; then
  for candidate in wine wine64; do
    if command -v "${candidate}" >/dev/null 2>&1; then
      wine_bin="$(command -v "${candidate}")"
      break
    fi
  done
fi
if [[ -z "${wine_bin}" ]]; then
  echo "package-windows: wine/wine64 not found; install wine64" >&2
  exit 1
fi
if ! command -v winepath >/dev/null 2>&1; then
  echo "package-windows: winepath not found; install the Wine tools" >&2
  exit 1
fi

export WINEPREFIX="${WINEPREFIX:-${root}/build/wineprefix-windeploy}"
export WINEDEBUG="${WINEDEBUG:--all}"

tmp_dir="$(mktemp -d)"
trap 'rm -rf -- "${tmp_dir}"' EXIT

qml_win="$(winepath -w "${root}/src/gui/qml")"
exe_win="$(winepath -w "${package_dir}/ft-gui.exe")"
if ! "${wine_bin}" "${windeployqt}" \
  --release \
  --no-translations \
  --compiler-runtime \
  --qmldir "${qml_win}" \
  "${exe_win}" >"${tmp_dir}/windeployqt.log" 2>&1; then
  echo "package-windows: windeployqt failed" >&2
  cat "${tmp_dir}/windeployqt.log" >&2
  exit 1
fi

# Keep the offscreen platform plugin for headless smoke checks (and for
# automation); qwindows remains the platform used by normal desktop runs.
if [[ -f "${qt_dir}/plugins/platforms/qoffscreen.dll" ]]; then
  mkdir -p "${package_dir}/platforms"
  install -m 0644 "${qt_dir}/plugins/platforms/qoffscreen.dll" \
    "${package_dir}/platforms/qoffscreen.dll"
fi

# --compiler-runtime makes windeployqt copy the Qt SDK's older MinGW runtime,
# which lacks symbols required by binaries built with the newer POSIX-threaded
# compiler (for example nanosleep64 in libwinpthread-1.dll). Deploy the runtime
# from the compiler that actually built ft.exe and ft-gui.exe.
for runtime_dll in libwinpthread-1.dll libstdc++-6.dll libgcc_s_seh-1.dll; do
  runtime_path="$("${mingw_cxx}" -print-file-name="${runtime_dll}")"
  if [[ ! -f "${runtime_path}" ]]; then
    echo "package-windows: cannot locate compiler runtime ${runtime_dll}" >&2
    exit 1
  fi
  install -m 0644 "${runtime_path}" "${package_dir}/${runtime_dll}"
done

if ! command -v python3 >/dev/null 2>&1; then
  echo "package-windows: python3 is required for the package import check" >&2
  exit 1
fi
if ! python3 "${root}/scripts/check-windows-package-imports.py" "${package_dir}"; then
  echo "package-windows: packaged runtime imports are incomplete" >&2
  exit 1
fi

install -m 0644 "${root}/third_party/qt/LGPL-3.0.txt" "${package_dir}/licenses/LGPL-3.0.txt"
install -m 0644 "${root}/third_party/qt/README.md" "${package_dir}/licenses/Qt-README.md"
install -m 0644 "${root}/third_party/README.md" \
  "${package_dir}/licenses/third_party-README.md"
install -m 0644 "${root}/third_party/nlohmann/LICENSE.MIT" \
  "${package_dir}/licenses/nlohmann-LICENSE.MIT"
install -m 0644 "${root}/packaging/NOTICE.txt" "${package_dir}/licenses/NOTICE.txt"
install -m 0644 "${tools_dir}/NOTICE.txt" \
  "${package_dir}/licenses/platform-tools-NOTICE.txt"
install -m 0644 "${root}/packaging/7zip/LICENSE.txt" \
  "${package_dir}/licenses/7-Zip-LICENSE.txt"
install -m 0644 "${root}/packaging/7zip/README.txt" \
  "${package_dir}/licenses/7-Zip-SFX-README.txt"

sed \
  -e "s|@QT_VERSION@|${qt_version}|g" \
  "${root}/packaging/Qt-notice.txt.in" >"${package_dir}/licenses/Qt-notice.txt"
sed \
  -e "s|@FT_VERSION@|${version}|g" \
  -e "s|@QT_VERSION@|${qt_version}|g" \
  -e "s|@PLATFORM_TOOLS_VERSION@|${platform_tools_version}|g" \
  "${root}/packaging/README-windows.txt.in" >"${package_dir}/README.txt"

if [[ -d "${qt_dir}/sbom" ]]; then
  for spdx in "${qt_dir}"/sbom/*.spdx; do
    [[ -f "${spdx}" ]] || continue
    case "${spdx}" in
      *.source.spdx) continue ;;
    esac
    install -m 0644 "${spdx}" "${package_dir}/licenses/qt-distribution/"
  done
fi

if ! (
  cd "${package_dir}"
  "${wine_bin}" ./ft.exe version --json >"${tmp_dir}/version.json" \
    2>"${tmp_dir}/version.err" </dev/null
); then
  echo "package-windows: packaged CLI failed under Wine" >&2
  cat "${tmp_dir}/version.err" >&2
  exit 1
fi
if ! grep -q "\"version\": \"${version}\"" "${tmp_dir}/version.json"; then
  echo "package-windows: packaged CLI version check failed" >&2
  cat "${tmp_dir}/version.json" >&2
  cat "${tmp_dir}/version.err" >&2
  exit 1
fi

if ! (
  cd "${package_dir}"
  "${wine_bin}" ./ft.exe devices --dry-run --json >"${tmp_dir}/dry-run.json" \
    2>"${tmp_dir}/dry-run.err" </dev/null
); then
  echo "package-windows: packaged CLI devices check failed under Wine" >&2
  cat "${tmp_dir}/dry-run.err" >&2
  exit 1
fi
if ! grep -q 'tools\\\\platform-tools\\\\windows\\\\adb.exe' "${tmp_dir}/dry-run.json" ||
   ! grep -q 'tools\\\\platform-tools\\\\windows\\\\fastboot.exe' "${tmp_dir}/dry-run.json"; then
  echo "package-windows: packaged CLI did not resolve the bundled platform-tools" >&2
  cat "${tmp_dir}/dry-run.json" >&2
  exit 1
fi

screenshot_win="$(winepath -w "${tmp_dir}/ft-gui-demo.png")"
if ! (
  cd "${package_dir}"
  QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_LOGGING_TO_CONSOLE=1 \
    timeout 60 "${wine_bin}" ./ft-gui.exe --demo --screenshot "${screenshot_win}" \
    >"${tmp_dir}/gui.out" 2>"${tmp_dir}/gui.err" </dev/null
); then
  echo "package-windows: packaged GUI demo failed under Wine" >&2
  cat "${tmp_dir}/gui.out" >&2
  cat "${tmp_dir}/gui.err" >&2
  exit 1
fi
if [[ ! -s "${tmp_dir}/ft-gui-demo.png" ]]; then
  echo "package-windows: packaged GUI demo screenshot was not produced" >&2
  cat "${tmp_dir}/gui.out" >&2
  cat "${tmp_dir}/gui.err" >&2
  exit 1
fi

# The bundled Windows AI runtime must at least start under Wine. It contains
# only the official Node executable and the DSH package; no Liuguang settings,
# API keys or device tokens.
if ! (
  cd "${package_dir}"
  "${wine_bin}" ./ai/dsh-runtime/node.exe --version >"${tmp_dir}/node-version.txt" \
    2>"${tmp_dir}/node-version.err" </dev/null
); then
  echo "package-windows: bundled node.exe failed to start under Wine" >&2
  cat "${tmp_dir}/node-version.err" >&2
  exit 1
fi
if ! grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+' "${tmp_dir}/node-version.txt"; then
  echo "package-windows: bundled node.exe did not report a version" >&2
  cat "${tmp_dir}/node-version.txt" >&2
  exit 1
fi
if ! (
  cd "${package_dir}"
  DSH_HOME="$(winepath -w "${tmp_dir}/dsh-home")" "${wine_bin}" ./ai/dsh-runtime/node.exe \
    ./ai/dsh-runtime/dsh/lib/bin.js --version >"${tmp_dir}/dsh-version.txt" \
    2>"${tmp_dir}/dsh-version.err" </dev/null
); then
  echo "package-windows: bundled DSH runtime failed to start under Wine" >&2
  cat "${tmp_dir}/dsh-version.err" >&2
  exit 1
fi
if [[ ! -s "${tmp_dir}/dsh-version.txt" ]]; then
  echo "package-windows: bundled DSH runtime did not report a version" >&2
  cat "${tmp_dir}/dsh-version.err" >&2
  exit 1
fi
if [[ ! -f "${package_dir}/ai/dsh-home/profiles/liuguang/package.json" ||
      ! -f "${package_dir}/ai/dsh-home/profiles/liuguang/node_modules/liuguang-dsh-assistant-prompt/index.js" ]]; then
  echo "package-windows: packaged AI home template or prompt plugin is missing" >&2
  exit 1
fi
if [[ -n "$(find "${package_dir}/ai" -type f \
    \( -name 'device-token' -o -name 'api-key.txt' -o -name 'settings.json' \) \
    -print -quit)" ]]; then
  echo "package-windows: package contains user AI secrets or settings" >&2
  exit 1
fi

rm -f -- "${archive}" "${archive}.sha256"
payload="${tmp_dir}/liuguang-windows.7z"
if ! (cd "${package_dir}" && 7z a -t7z -mx=5 "${payload}" . >/dev/null); then
  echo "package-windows: failed to create the 7z payload" >&2
  exit 1
fi
sfx_config_crlf="${tmp_dir}/windows-sfx.txt"
sed 's/$/\r/' "${sfx_config}" >"${sfx_config_crlf}"
cat "${sfx_stub}" "${sfx_config_crlf}" "${payload}" >"${archive}"

version4="${version}"
if [[ "${version4}" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  version4="${version4}.0"
fi
archive_win="$(winepath -w "${archive}")"
icon_win="$(winepath -w "${icon}")"
if ! "${wine_bin}" "${rcedit}" "${archive_win}" \
    --set-icon "${icon_win}" \
    --set-file-version "${version4}" \
    --set-product-version "${version4}" \
    --set-version-string "ProductName" "Liuguang" \
    --set-version-string "FileDescription" "流光 Liuguang" \
    --set-version-string "CompanyName" "袙褬" \
    --set-version-string "OriginalFilename" "${archive_name}" \
    --set-version-string "LegalCopyright" "Copyright (c) 袙褬" \
    >"${tmp_dir}/rcedit.log" 2>&1; then
  echo "package-windows: failed to stamp icon and version info onto the single-file exe" >&2
  cat "${tmp_dir}/rcedit.log" >&2
  exit 1
fi

(cd "${dist_root}" && sha256sum "${archive_name}" >"${archive_name}.sha256")

echo "package-windows: created ${archive}"
echo "package-windows: sha256 ${archive}.sha256"
