#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_BUILD_DIR:-${root}/build/release-gui}"
dist_root="${FT_DIST_DIR:-${root}/dist}"
skip_build="${FT_SKIP_BUILD:-0}"
qmake_bin="${QMAKE6:-qmake6}"

if [[ "${skip_build}" != "1" ]]; then
  cmake --preset release-gui
  cmake --build --preset release-gui
fi

for binary in ft ft-gui; do
  if [[ ! -x "${build_dir}/${binary}" ]]; then
    echo "package-linux: ${build_dir}/${binary} is missing; build release-gui first" >&2
    exit 1
  fi
done

tools_dir="${root}/tools/platform-tools/linux"
for file in adb fastboot NOTICE.txt source.properties; do
  if [[ ! -f "${tools_dir}/${file}" ]]; then
    echo "package-linux: missing bundled tool input ${tools_dir}/${file}" >&2
    echo "package-linux: run ./scripts/fetch-platform-tools.sh linux first" >&2
    exit 1
  fi
done

if ! command -v "${qmake_bin}" >/dev/null 2>&1; then
  echo "package-linux: ${qmake_bin} not found; install the Qt 6 development packages" >&2
  exit 1
fi

version="$(sed -n 's/^project(ft VERSION \([^ ]*\).*/\1/p' "${root}/CMakeLists.txt" | head -n 1)"
if [[ -z "${version}" ]]; then
  echo "package-linux: could not read the project version" >&2
  exit 1
fi
ai_runtime_dir="${FT_AI_RUNTIME_DIR:-${root}/build/ai-runtime/linux}"
if [[ ! -x "${ai_runtime_dir}/node" ||
      ! -f "${ai_runtime_dir}/dsh/lib/bin.js" ]]; then
  echo "package-linux: complete AI runtime not found at ${ai_runtime_dir}" >&2
  echo "package-linux: run ./scripts/build-ai-runtime.sh linux first" >&2
  exit 1
fi
qt_version="$("${qmake_bin}" -query QT_VERSION)"
qt_qml="$("${qmake_bin}" -query QT_INSTALL_QML)"
qt_plugins="$("${qmake_bin}" -query QT_INSTALL_PLUGINS)"
platform_tools_version="$(sed -n 's/^Pkg.Revision=//p' "${tools_dir}/source.properties" | head -n 1)"
platform_tools_version="${platform_tools_version:-unknown}"
build_os="Linux"
if [[ -r /etc/os-release ]]; then
  build_os="$(sed -n 's/^PRETTY_NAME=//p' /etc/os-release | tr -d '"' | head -n 1)"
  build_os="${build_os:-Linux}"
fi

package_name="liuguang-${version}-linux-x86_64"
package_dir="${dist_root}/${package_name}"
archive="${dist_root}/${package_name}.tar.gz"

case "${package_dir}" in
  "${dist_root}"/liuguang-*-linux-x86_64) ;;
  *)
    echo "package-linux: refusing to remove unexpected staging path ${package_dir}" >&2
    exit 1
    ;;
esac

mkdir -p "${dist_root}"
rm -rf -- "${package_dir}"
mkdir -p \
  "${package_dir}/bin" \
  "${package_dir}/libexec" \
  "${package_dir}/lib/qt6/plugins" \
  "${package_dir}/share/qt6/qml" \
  "${package_dir}/tools/platform-tools/linux" \
  "${package_dir}/licenses"

install -m 0755 "${build_dir}/ft" "${package_dir}/bin/ft"
install -m 0755 "${build_dir}/ft-gui" "${package_dir}/libexec/ft-gui"
mkdir -p "${package_dir}/share/liuguang/plugins"
cp -a "${root}/plugins/liuguang-assistant-prompt" \
  "${package_dir}/share/liuguang/plugins/liuguang-dsh-assistant-prompt"
"${root}/scripts/stage-ai-package.sh" \
  "${package_dir}/ai" "${ai_runtime_dir}"

cat >"${package_dir}/bin/ft-gui" <<'FT_GUI_LAUNCHER'
#!/bin/sh
set -eu
bin_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root_dir=$(CDPATH= cd -- "$bin_dir/.." && pwd)
if [ -n "${LD_LIBRARY_PATH:-}" ]; then
  export LD_LIBRARY_PATH="${root_dir}/lib:${LD_LIBRARY_PATH}"
else
  export LD_LIBRARY_PATH="${root_dir}/lib"
fi
if [ -n "${QT_PLUGIN_PATH:-}" ]; then
  export QT_PLUGIN_PATH="${root_dir}/lib/qt6/plugins:${QT_PLUGIN_PATH}"
else
  export QT_PLUGIN_PATH="${root_dir}/lib/qt6/plugins"
fi
if [ -n "${QML_IMPORT_PATH:-}" ]; then
  export QML_IMPORT_PATH="${root_dir}/share/qt6/qml:${QML_IMPORT_PATH}"
else
  export QML_IMPORT_PATH="${root_dir}/share/qt6/qml"
fi
export QML2_IMPORT_PATH="${QML_IMPORT_PATH}"
exec "${root_dir}/libexec/ft-gui" "$@"
FT_GUI_LAUNCHER
chmod 0755 "${package_dir}/bin/ft-gui"

install -m 0755 "${tools_dir}/adb" "${package_dir}/tools/platform-tools/linux/adb"
install -m 0755 "${tools_dir}/fastboot" "${package_dir}/tools/platform-tools/linux/fastboot"
install -m 0644 "${tools_dir}/NOTICE.txt" "${package_dir}/tools/platform-tools/linux/NOTICE.txt"
install -m 0644 "${tools_dir}/source.properties" \
  "${package_dir}/tools/platform-tools/linux/source.properties"

cp -a "${qt_qml}/." "${package_dir}/share/qt6/qml/"

install -D -m 0644 "${root}/packaging/liuguang.desktop" \
  "${package_dir}/share/applications/liuguang.desktop"
for size in 16 32 48 128 256 512; do
  install -D -m 0644 "${root}/assets/icons/liuguang-${size}.png" \
    "${package_dir}/share/icons/hicolor/${size}x${size}/apps/liuguang.png"
done

copy_plugin_file() {
  local relative="$1"
  local source="${qt_plugins}/${relative}"
  if [[ ! -f "${source}" ]]; then
    echo "package-linux: required Qt plugin ${source} is missing" >&2
    exit 1
  fi
  install -D -m 0644 "${source}" "${package_dir}/lib/qt6/plugins/${relative}"
}

for required_plugin in \
  platforms/libqxcb.so \
  platforms/libqoffscreen.so; do
  copy_plugin_file "${required_plugin}"
done
for optional_plugin in \
  platforms/libqwayland.so \
  platforms/libqminimal.so; do
  if [[ -f "${qt_plugins}/${optional_plugin}" ]]; then
    copy_plugin_file "${optional_plugin}"
  fi
done

for plugin_dir in \
  xcbglintegrations \
  wayland-shell-integration \
  wayland-graphics-integration-client \
  wayland-decoration-client; do
  if [[ -d "${qt_plugins}/${plugin_dir}" ]]; then
    mkdir -p "${package_dir}/lib/qt6/plugins/${plugin_dir}"
    cp -a "${qt_plugins}/${plugin_dir}/." \
      "${package_dir}/lib/qt6/plugins/${plugin_dir}/"
  fi
done

if [[ -f "${qt_plugins}/platforminputcontexts/libcomposeplatforminputcontextplugin.so" ]]; then
  copy_plugin_file platforminputcontexts/libcomposeplatforminputcontextplugin.so
fi

for plugin_dir in imageformats iconengines; do
  if [[ -d "${qt_plugins}/${plugin_dir}" ]]; then
    mkdir -p "${package_dir}/lib/qt6/plugins/${plugin_dir}"
    cp -a "${qt_plugins}/${plugin_dir}/." \
      "${package_dir}/lib/qt6/plugins/${plugin_dir}/"
  fi
done

python3 "${root}/scripts/collect-linux-qt-deps.py" \
  --dest "${package_dir}/lib" \
  --exclude-file "${root}/scripts/linux-runtime-excludes.txt" \
  "${package_dir}/libexec/ft-gui" \
  "${package_dir}/lib/qt6/plugins" \
  "${package_dir}/share/qt6/qml"

install -m 0644 "${root}/third_party/qt/LGPL-3.0.txt" "${package_dir}/licenses/LGPL-3.0.txt"
install -m 0644 "${root}/third_party/qt/README.md" "${package_dir}/licenses/Qt-README.md"
install -m 0644 "${root}/third_party/README.md" \
  "${package_dir}/licenses/third_party-README.md"
install -m 0644 "${root}/third_party/nlohmann/LICENSE.MIT" \
  "${package_dir}/licenses/nlohmann-LICENSE.MIT"
install -m 0644 "${root}/packaging/NOTICE.txt" "${package_dir}/licenses/NOTICE.txt"
install -m 0644 "${tools_dir}/NOTICE.txt" \
  "${package_dir}/licenses/platform-tools-NOTICE.txt"

sed \
  -e "s|@QT_VERSION@|${qt_version}|g" \
  "${root}/packaging/Qt-notice.txt.in" >"${package_dir}/licenses/Qt-notice.txt"
sed \
  -e "s|@FT_VERSION@|${version}|g" \
  -e "s|@QT_VERSION@|${qt_version}|g" \
  -e "s|@PLATFORM_TOOLS_VERSION@|${platform_tools_version}|g" \
  -e "s|@BUILD_OS@|${build_os}|g" \
  "${root}/packaging/README-linux.txt.in" >"${package_dir}/README.txt"

# Include the Qt copyright files available from the Ubuntu packages whose
# runtime libraries are deployed. Missing files are not fatal.
mkdir -p "${package_dir}/licenses/qt-distribution"
for package in \
  qt6-base-dev \
  qt6-declarative-dev \
  qt6-svg-dev \
  qt6-qpa-plugins \
  libqt6waylandclient6 \
  libqt6wlshellintegration6; do
  copyright="/usr/share/doc/${package}/copyright"
  if [[ -f "${copyright}" ]]; then
    install -m 0644 "${copyright}" \
      "${package_dir}/licenses/qt-distribution/${package}.copyright.txt"
  fi
done

(
  cd "${package_dir}/lib"
  find . -maxdepth 1 -type f -name '*.so*' -printf '%f\n' | sort
) >"${package_dir}/licenses/bundled-libraries.txt"

tmp_dir="$(mktemp -d)"
trap 'rm -rf -- "${tmp_dir}"' EXIT

# Verify that the bundled platform-tools resolve from the package itself.
(
  cd "${package_dir}"
  "${package_dir}/bin/ft" devices --dry-run --json >"${tmp_dir}/dry-run.json"
)
if ! grep -q 'tools/platform-tools/linux/adb' "${tmp_dir}/dry-run.json" ||
   ! grep -q 'tools/platform-tools/linux/fastboot' "${tmp_dir}/dry-run.json"; then
  echo "package-linux: packaged CLI did not resolve the bundled platform-tools" >&2
  cat "${tmp_dir}/dry-run.json" >&2
  exit 1
fi

# Exercise the packaged Qt runtime, QML modules and Qt plugins offscreen.
(
  cd "${package_dir}"
  QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
    timeout 30 "${package_dir}/bin/ft-gui" --smoke \
    --adb-path "${root}/tests/gui/fake_adb.sh" \
    --fastboot-path "${root}/tests/gui/fake_fastboot.sh" \
    2>"${tmp_dir}/gui-smoke.log"
)
if ! grep -q "Reboot completed: device 'GUIFB' to 'fastbootd'." "${tmp_dir}/gui-smoke.log"; then
  echo "package-linux: packaged GUI smoke did not complete" >&2
  cat "${tmp_dir}/gui-smoke.log" >&2
  exit 1
fi
if grep -Eq 'ReferenceError|TypeError|QQmlApplicationEngine failed|Binding loop|is not defined' \
    "${tmp_dir}/gui-smoke.log"; then
  echo "package-linux: packaged GUI reported a QML runtime error" >&2
  cat "${tmp_dir}/gui-smoke.log" >&2
  exit 1
fi

# The packaged AI runtime must execute on its own and carry a clean profile
# template; user settings and tokens are never part of the package.
packaged_runtime="${package_dir}/ai/dsh-runtime"
"${packaged_runtime}/node" --version >/dev/null
if ! DSH_HOME="${tmp_dir}/dsh-home" \
    "${packaged_runtime}/node" "${packaged_runtime}/dsh/lib/bin.js" \
    --version >/dev/null; then
  echo "package-linux: packaged DSH runtime failed to start" >&2
  exit 1
fi
if [[ ! -f "${package_dir}/ai/dsh-home/profiles/liuguang/package.json" ||
      ! -f "${package_dir}/ai/dsh-home/profiles/liuguang/node_modules/liuguang-dsh-assistant-prompt/index.js" ]]; then
  echo "package-linux: packaged AI home template or prompt plugin is missing" >&2
  exit 1
fi
if [[ -n "$(find "${package_dir}/ai" -type f \
    \( -name 'device-token' -o -name 'api-key.txt' -o -name 'settings.json' \) \
    -print -quit)" ]]; then
  echo "package-linux: package contains user AI secrets or settings" >&2
  exit 1
fi

rm -f -- "${archive}" "${archive}.sha256"
tar -C "${dist_root}" -czf "${archive}" "${package_name}"
(cd "${dist_root}" && sha256sum "$(basename "${archive}")" >"$(basename "${archive}").sha256")

echo "package-linux: created ${archive}"
echo "package-linux: sha256 ${archive}.sha256"
