#!/usr/bin/env bash
# Official-source settings GUI check against the local mock quota server.
# Verifies the default official source, automatic device registration,
# /v1/models + /api/me display, GitHub Device Flow UI, the locked prompt switch,
# enabling the assistant, and saving settings.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_GUI_BUILD_DIR:-${root}/build/gui}"
gui="${build_dir}/ft-gui"

for tool in xvfb-run xdotool import python3; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "ai-official-settings-smoke: required tool not found: ${tool}" >&2
    exit 1
  fi
done
if [[ ! -x "${gui}" ]]; then
  echo "ai-official-settings-smoke: ${gui} not found; run cmake --preset gui && cmake --build --preset gui" >&2
  exit 1
fi

tmp="$(mktemp -d)"
mock_pid=""
cleanup() {
  if [[ -n "${mock_pid}" ]]; then
    kill "${mock_pid}" 2>/dev/null || true
  fi
  if [[ "${FT_KEEP_TMP:-0}" == "1" ]]; then
    echo "ai-official-settings-smoke: kept ${tmp}"
  else
    rm -rf "${tmp}"
  fi
}
trap cleanup EXIT

port="$(python3 - <<'PY'
import socket
s = socket.socket()
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
)"
data="${tmp}/data"
mkdir -p "${data}/ai"
python3 "${root}/tests/ai/mock_liuguang_server.py" \
  --port "${port}" --github-polls-to-bind 2 --retry-after 1 \
  >"${tmp}/mock.out" 2>"${tmp}/mock.err" &
mock_pid=$!
for _ in $(seq 1 50); do
  if python3 - "${port}" <<'PY' >/dev/null 2>&1
import socket
import sys
s = socket.socket()
s.settimeout(0.2)
s.connect(("127.0.0.1", int(sys.argv[1])))
s.close()
PY
  then
    break
  fi
  sleep 0.1
done

cat >"${tmp}/inner.sh" <<INNER
#!/usr/bin/env bash
set -euo pipefail
export QT_QPA_PLATFORM=xcb
export QT_IM_MODULE=plain
export QT_IM_MODULES=plain
export GTK_IM_MODULE=plain
export CLUTTER_IM_MODULE=plain
export XMODIFIERS=@im=none
export LIUGUANG_DATA_DIR="${data}"
export LIUGUANG_OFFICIAL_BASE_URL="http://127.0.0.1:${port}/v1"
"${gui}" --adb-path "${root}/tests/gui/fake_adb.sh" \
  --fastboot-path "${root}/tests/gui/fake_fastboot.sh" --size 1280x800 \
  >"${tmp}/app.log" 2>&1 &
app_pid=\$!
trap 'kill \$app_pid 2>/dev/null || true' EXIT
sleep 4
# Sidebar: AI assistant, then the top-right settings entry (inside the panel).
xdotool mousemove 100 220 click 1
sleep 1
xdotool mousemove 1195 80 click 1
sleep 1.2
# Wait for the automatic device registration to complete.
for _ in \$(seq 1 40); do
  if [[ -f "${data}/ai/device-token" ]]; then
    break
  fi
  sleep 0.2
done
sleep 0.8
# Account & quota category: bind GitHub through the UI (retry_after polling).
xdotool mousemove 330 146 click 1
sleep 0.6
import -window root "${tmp}/01-settings.png" || true
xdotool mousemove 518 417 click 1
sleep 4
import -window root "${tmp}/02-bound.png" || true
# The prompt switch is locked while the official source is selected.
xdotool mousemove 330 258 click 1
sleep 0.6
xdotool mousemove 1229 226 click 1
sleep 0.3
# Turn on the assistant in API source & model, then save.
xdotool mousemove 330 186 click 1
sleep 0.6
xdotool mousemove 1214 351 click 1
sleep 0.3
xdotool mousemove 483 521 click 1
sleep 0.5
# Retry once in case the panel was still settling on a slow runner.
if [[ ! -f "${data}/ai/settings.json" ]]; then
  xdotool mousemove 483 521 click 1
fi
for _ in \$(seq 1 40); do
  if [[ -f "${data}/ai/settings.json" ]]; then
    break
  fi
  sleep 0.2
done
sleep 0.5
import -window root "${tmp}/03-saved.png" || true
kill "\${app_pid}" 2>/dev/null || true
wait "\${app_pid}" 2>/dev/null || true
INNER
chmod +x "${tmp}/inner.sh"

status=0
if ! timeout 90 xvfb-run -a -s '-screen 0 1280x800x24' bash "${tmp}/inner.sh" \
    >"${tmp}/xvfb.log" 2>&1; then
  status=1
fi

if [[ "${status}" -ne 0 || ! -f "${data}/ai/settings.json" ]]; then
  echo "ai-official-settings-smoke: FAILED" >&2
  cat "${tmp}/xvfb.log" >&2 || true
  cat "${tmp}/app.log" >&2 || true
  cat "${tmp}/mock.err" >&2 || true
  exit 1
fi
if grep -E 'ReferenceError|TypeError|qml:' "${tmp}/app.log" >/dev/null 2>&1; then
  echo "ai-official-settings-smoke: QML errors in app log" >&2
  cat "${tmp}/app.log" >&2
  exit 1
fi

stats="$(curl -sS "http://127.0.0.1:${port}/__mock/stats")"
python3 - "${data}/ai/settings.json" "${data}/ai/device-token" "${stats}" <<'PY'
import json
import os
import stat
import sys

settings = json.load(open(sys.argv[1], encoding="utf-8"))
assert settings.get("api_source") == "official_quota", settings
assert settings.get("model") == "deepseek-flash", settings
assert settings.get("enabled") is True, settings
assert settings.get("prompt_plugin_enabled") is True, settings
token_path = sys.argv[2]
assert os.path.isfile(token_path), token_path
mode = stat.S_IMODE(os.stat(token_path).st_mode)
assert mode == 0o600, oct(mode)
assert os.path.getsize(token_path) > 0
stats = json.loads(sys.argv[3])
counts = stats["counts"]
assert counts.get("/api/device/register", 0) >= 1, counts
assert counts.get("/v1/models", 0) >= 1, counts
assert counts.get("/api/me", 0) >= 2, counts
assert counts.get("/api/account/github/start", 0) == 1, counts
assert counts.get("/api/account/github/poll", 0) == 2, counts
assert stats.get("bound") is True, stats
print("ai-official-settings-smoke: official default registered device and loaded models/quota")
print("ai-official-settings-smoke: GitHub Device Flow bound through the UI")
print("ai-official-settings-smoke: locked prompt switch stayed on; settings saved")
PY
echo "ai-official-settings-smoke: PASSED"
