#!/usr/bin/env bash
# End-to-end AI smoke: real DSH runtime, fake adb device, mock OpenAI model.
#
# It uses a temporary Liuguang data directory, so user settings and sessions
# are left alone. The DSH runtime is taken from Liuguang's own data directory
# (or FT_AI_RUNTIME_SOURCE); no model API is called.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_GUI_BUILD_DIR:-${root}/build/gui}"
gui="${build_dir}/ft-gui"
runtime_source="${FT_AI_RUNTIME_SOURCE:-${LIUGUANG_DATA_DIR:-${XDG_DATA_HOME:-${HOME}/.local/share}/liuguang}/ai/dsh-runtime}"

for tool in xvfb-run xdotool import python3; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "ai-smoke: required tool not found: ${tool}" >&2
    exit 1
  fi
done
if [[ ! -x "${gui}" ]]; then
  echo "ai-smoke: ${gui} not found; run cmake --preset gui && cmake --build --preset gui" >&2
  exit 1
fi
if [[ ! -f "${runtime_source}/node" ||
      ! -f "${runtime_source}/dsh/lib/bin.js" ]]; then
  echo "ai-smoke: DSH runtime not found at ${runtime_source}" >&2
  echo "ai-smoke: run scripts/prepare-ai-runtime.sh first, or set FT_AI_RUNTIME_SOURCE" >&2
  exit 1
fi
runtime_source="$(cd "${runtime_source}" && pwd)"

tmp="$(mktemp -d)"
mock_pid=""
cleanup() {
  if [[ -n "${mock_pid}" ]]; then
    kill "${mock_pid}" 2>/dev/null || true
  fi
  if [[ "${FT_KEEP_TMP:-0}" == "1" ]]; then
    echo "ai-smoke: kept ${tmp}"
  else
    rm -rf "${tmp}"
  fi
}
trap cleanup EXIT

port="$(python3 - <<'PY'
import socket
socket.setdefaulttimeout(0.2)
s = socket.socket()
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
)"

mkdir -p "${tmp}/data/ai" "${tmp}/data/ai/dsh-home"
ln -s "${runtime_source}" "${tmp}/data/ai/dsh-runtime"
cat > "${tmp}/data/ai/settings.json" <<EOF
{
  "version": 1,
  "enabled": true,
  "base_url": "http://127.0.0.1:${port}/v1",
  "model": "mock-model",
  "api_source": "byok"
}
EOF
printf 'ai-smoke-key' > "${tmp}/data/ai/api-key.txt"
chmod 600 "${tmp}/data/ai/api-key.txt"
cat > "${tmp}/fake_fastboot.sh" <<'EOF'
#!/bin/sh
exit 0
EOF
chmod +x "${tmp}/fake_fastboot.sh"

python3 "${root}/tests/ai/mock_openai_server.py" \
  --port "${port}" --log "${tmp}/requests.jsonl" \
  >"${tmp}/mock.out" 2>"${tmp}/mock.err" &
mock_pid=$!

for _ in $(seq 1 50); do
  if python3 - "$port" <<'PY' >/dev/null 2>&1
import socket
import sys
socket.setdefaulttimeout(0.2)
s = socket.socket()
s.connect(("127.0.0.1", int(sys.argv[1])))
s.close()
PY
  then
    break
  fi
  sleep 0.1
done

cat > "${tmp}/inner.sh" <<EOF
#!/usr/bin/env bash
set -euo pipefail
export QT_QPA_PLATFORM=xcb
export QT_IM_MODULE=plain
export QT_IM_MODULES=plain
export GTK_IM_MODULE=plain
export CLUTTER_IM_MODULE=plain
export XMODIFIERS=@im=none
export LIUGUANG_DATA_DIR="${tmp}/data"
"${gui}" --adb-path "${root}/tests/gui/fake_adb.sh" \
  --fastboot-path "${tmp}/fake_fastboot.sh" --size 1280x800 \
  >"${tmp}/app.log" 2>&1 &
app_pid=\$!
cleanup_app() { kill "\${app_pid}" 2>/dev/null || true; }
trap cleanup_app EXIT
sleep 4
xdotool mousemove 100 220 click 1
sleep 1
xdotool mousemove 600 724 click 1
sleep 0.3
xdotool type --delay 5 'What is the selected device state?'
xdotool key Return
for _ in \$(seq 1 60); do
  if [[ -f "${tmp}/data/ai/tool-calls.jsonl" ]] &&
     grep -q 'GUISERIAL' "${tmp}/data/ai/tool-calls.jsonl"; then
    break
  fi
  sleep 1
done
sleep 1
import -window root "${tmp}/ai-smoke.png" || true
kill "\${app_pid}" 2>/dev/null || true
wait "\${app_pid}" 2>/dev/null || true
EOF
chmod +x "${tmp}/inner.sh"

status=0
if ! timeout 120 xvfb-run -a -s '-screen 0 1280x800x24' bash "${tmp}/inner.sh" \
    >"${tmp}/xvfb.log" 2>&1; then
  status=1
fi

tool_log="${tmp}/data/ai/tool-calls.jsonl"
if [[ "${status}" -ne 0 ]] ||
   [[ ! -f "${tool_log}" ]] ||
   ! grep -q 'GUISERIAL' "${tool_log}" ||
   ! grep -q 'captured_at' "${tool_log}" ||
   ! grep -q '"status":"completed"' "${tool_log}"; then
  echo "ai-smoke: FAILED" >&2
  cat "${tmp}/xvfb.log" >&2 || true
  echo '--- app log ---' >&2
  cat "${tmp}/app.log" >&2 || true
  echo '--- tool log ---' >&2
  cat "${tool_log}" >&2 || true
  echo '--- mock stderr ---' >&2
  cat "${tmp}/mock.err" >&2 || true
  exit 1
fi
if grep -RIn 'ai-smoke-key' "${tmp}/data/ai/settings.json" \
    "${tmp}/data/ai/ai.log" "${tool_log}" >/dev/null 2>&1; then
  echo "ai-smoke: FAILED: API key leaked into settings or logs" >&2
  exit 1
fi

python3 - "${tmp}/requests.jsonl" <<'PY'
import json
import sys

requests = [json.loads(line) for line in open(sys.argv[1], encoding="utf-8")]
assert len(requests) >= 2, "DSH did not feed the tool result back to the model"
assert any(
    message.get("role") == "tool" and "GUISERIAL" in str(message.get("content"))
    for message in requests[-1].get("messages", [])
), "the second model request does not contain the device tool result"
PY

echo "ai-smoke: real DSH called liuguang_device_state through Liuguang's bridge"
echo "ai-smoke: mock model received the GUISERIAL snapshot answer path; no real model was called"
