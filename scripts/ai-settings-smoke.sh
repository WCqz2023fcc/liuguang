#!/usr/bin/env bash
# BYOK AI settings end-to-end check: fetch /models from the entered Base URL
# and API key, auto-select the single model, save, and verify settings.json.
#
# Real DSH is not needed. Uses a temporary LIUGUANG_DATA_DIR, fake adb and
# fastboot, and the mock OpenAI-compatible server. The settings file is seeded
# with api_source=byok so the run does not touch the official service.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_GUI_BUILD_DIR:-${root}/build/gui}"
gui="${build_dir}/ft-gui"

for tool in xvfb-run xdotool import python3; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "ai-settings-smoke: required tool not found: ${tool}" >&2
    exit 1
  fi
done
if [[ ! -x "${gui}" ]]; then
  echo "ai-settings-smoke: ${gui} not found; run cmake --preset gui && cmake --build --preset gui" >&2
  exit 1
fi

tmp="$(mktemp -d)"
mock_pid=""
cleanup() {
  if [[ -n "${mock_pid}" ]]; then
    kill "${mock_pid}" 2>/dev/null || true
  fi
  if [[ "${FT_KEEP_TMP:-0}" == "1" ]]; then
    echo "ai-settings-smoke: kept ${tmp}"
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
mkdir -p "${data}/ai" "${data}/ai/workspace"
cat >"${data}/ai/settings.json" <<'JSON'
{"version":1,"enabled":false,"base_url":"","model":"","api_source":"byok","prompt_plugin_enabled":true}
JSON
cat >"${tmp}/fake_fastboot.sh" <<'SH'
#!/bin/sh
exit 0
SH
chmod +x "${tmp}/fake_fastboot.sh"

python3 "${root}/tests/ai/mock_openai_server.py" \
  --port "${port}" --models mock-model --log "${tmp}/requests.jsonl" \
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
"${gui}" --adb-path "${root}/tests/gui/fake_adb.sh" \
  --fastboot-path "${tmp}/fake_fastboot.sh" --size 1280x800 \
  >"${tmp}/app.log" 2>&1 &
app_pid=\$!
trap 'kill \$app_pid 2>/dev/null || true' EXIT
sleep 4
# Sidebar: AI assistant, then the top-right settings entry; the panel opens
# directly on API source & model when the assistant is unconfigured.
xdotool mousemove 100 220 click 1
sleep 1
xdotool mousemove 1195 80 click 1
sleep 1.2
# Base URL, then API Key. Leaving the key field triggers an automatic GET /models.
xdotool mousemove 800 416 click 1
sleep 0.2
xdotool type --delay 5 'http://127.0.0.1:${port}/v1'
xdotool mousemove 800 508 click 1
sleep 0.2
xdotool type --delay 5 'settings-smoke-key'
sleep 0.2
# Explicit fetch button as well; the controller de-duplicates the same request.
xdotool mousemove 1190 590 click 1
sleep 2
# Save with the model auto-selected from the one-item /models response.
xdotool mousemove 483 658 click 1
for _ in \$(seq 1 30); do
  if grep -q '127.0.0.1:${port}' "${data}/ai/settings.json" 2>/dev/null; then
    break
  fi
  sleep 0.3
done
import -window root "${tmp}/settings.png" || true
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
  echo "ai-settings-smoke: FAILED" >&2
  cat "${tmp}/xvfb.log" >&2 || true
  cat "${tmp}/app.log" >&2 || true
  exit 1
fi
if grep -E 'ReferenceError|TypeError|qml:' "${tmp}/app.log" >/dev/null 2>&1; then
  echo "ai-settings-smoke: QML errors in app log" >&2
  cat "${tmp}/app.log" >&2
  exit 1
fi

python3 - "${data}/ai/settings.json" "${port}" "${data}/ai/api-key.txt" <<'PY'
import json
import os
import sys

settings = json.load(open(sys.argv[1], encoding="utf-8"))
expected_base = f"http://127.0.0.1:{sys.argv[2]}/v1"
assert settings.get("base_url") == expected_base, settings
assert settings.get("model") == "mock-model", settings
assert settings.get("api_source") == "byok", settings
assert settings.get("prompt_plugin_enabled") is True, settings
assert settings.get("enabled") is False, settings
key_path = sys.argv[3]
assert open(key_path, encoding="utf-8").read().strip() == "settings-smoke-key"
assert os.path.exists(os.path.join(os.path.dirname(key_path), "device-token")) is False
print("ai-settings-smoke: GET {base}/models auto-selected the single model")
print("ai-settings-smoke: save persisted base_url/model/api_source")
PY
