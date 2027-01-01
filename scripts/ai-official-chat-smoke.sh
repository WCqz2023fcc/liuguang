#!/usr/bin/env bash
# Real DSH + mock official quota API chat smoke.
# The mock starts with the GitHub account already bound, as daily official use
# requires login. Verifies the official source passes its device token to DSH,
# that a normal SSE answer works, and that a 429 from the official service is
# shown with the backend reason without DSH retrying the request.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_GUI_BUILD_DIR:-${root}/build/gui}"
gui="${build_dir}/ft-gui"
runtime_source="${FT_AI_RUNTIME_SOURCE:-${LIUGUANG_DATA_DIR:-${XDG_DATA_HOME:-${HOME}/.local/share}/liuguang}/ai/dsh-runtime}"

for tool in xvfb-run xdotool import python3 curl; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "ai-official-chat-smoke: required tool not found: ${tool}" >&2
    exit 1
  fi
done
if [[ ! -x "${gui}" ]]; then
  echo "ai-official-chat-smoke: ${gui} not found; run cmake --preset gui && cmake --build --preset gui" >&2
  exit 1
fi
if [[ ! -f "${runtime_source}/node" ||
      ! -f "${runtime_source}/dsh/lib/bin.js" ]]; then
  echo "ai-official-chat-smoke: DSH runtime not found at ${runtime_source}" >&2
  echo "ai-official-chat-smoke: run scripts/prepare-ai-runtime.sh first, or set FT_AI_RUNTIME_SOURCE" >&2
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
    echo "ai-official-chat-smoke: kept ${tmp}"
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

mkdir -p "${tmp}/data/ai/dsh-home"
ln -s "${runtime_source}" "${tmp}/data/ai/dsh-runtime"
cat >"${tmp}/data/ai/settings.json" <<JSON
{
  "version": 1,
  "enabled": true,
  "base_url": "",
  "model": "deepseek-flash",
  "api_source": "official_quota",
  "prompt_plugin_enabled": true
}
JSON
cat >"${tmp}/fake_fastboot.sh" <<'SH'
#!/bin/sh
exit 0
SH
chmod +x "${tmp}/fake_fastboot.sh"

python3 "${root}/tests/ai/mock_liuguang_server.py" \
  --port "${port}" --retry-after 1 --github-bound \
  >"${tmp}/mock.out" 2>"${tmp}/mock.err" &
mock_pid=$!
for _ in $(seq 1 50); do
  if python3 - "$port" <<'PY' >/dev/null 2>&1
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
export LIUGUANG_DATA_DIR="${tmp}/data"
export LIUGUANG_OFFICIAL_BASE_URL="http://127.0.0.1:${port}/v1"
"${gui}" --adb-path "${root}/tests/gui/fake_adb.sh" \
  --fastboot-path "${tmp}/fake_fastboot.sh" --size 1280x800 \
  >"${tmp}/app.log" 2>&1 &
app_pid=\$!
trap 'kill \$app_pid 2>/dev/null || true' EXIT
sleep 4
# Sidebar: AI assistant.
xdotool mousemove 100 220 click 1
for _ in \$(seq 1 60); do
  if [[ -f "${tmp}/data/ai/device-token" ]]; then
    break
  fi
  sleep 0.2
done
sleep 1
# First message: normal official SSE answer.
xdotool mousemove 600 724 click 1
sleep 0.3
xdotool type --delay 5 'hello official quota'
xdotool key Return
answer=0
for _ in \$(seq 1 90); do
  if grep -Rqs 'MOCK-QUOTA-ANSWER' "${tmp}/data/ai/dsh-home/sessions" 2>/dev/null; then
    answer=1
    break
  fi
  sleep 1
done
if [[ "\${answer}" -ne 1 ]]; then
  import -window root "${tmp}/first-failed.png" || true
  echo "ai-official-chat-smoke: no answer from mock official API" >&2
  cat "${tmp}/app.log" >&2 || true
  exit 1
fi
sleep 1
# Second message: quota exhausted, DSH must surface the reason and not retry.
curl -sS -X POST -H 'Content-Type: application/json' \
  -d '{"chat_rate_limited":true}' \
  "http://127.0.0.1:${port}/__mock/state" >/dev/null
sleep 0.3
xdotool mousemove 600 724 click 1
sleep 0.3
xdotool type --delay 5 'second message should fail'
xdotool key Return
quota_error=0
for _ in \$(seq 1 60); do
  if grep -q '官方额度已用尽' "${tmp}/data/ai/ai.log" 2>/dev/null; then
    quota_error=1
    break
  fi
  sleep 1
done
sleep 1
import -window root "${tmp}/quota-error.png" || true
kill "\${app_pid}" 2>/dev/null || true
wait "\${app_pid}" 2>/dev/null || true
if [[ "\${quota_error}" -ne 1 ]]; then
  echo "ai-official-chat-smoke: quota failure was not shown" >&2
  cat "${tmp}/data/ai/ai.log" >&2 || true
  exit 1
fi
INNER
chmod +x "${tmp}/inner.sh"

status=0
if ! timeout 180 xvfb-run -a -s '-screen 0 1280x800x24' bash "${tmp}/inner.sh" \
    >"${tmp}/xvfb.log" 2>&1; then
  status=1
fi

if [[ "${status}" -ne 0 ]]; then
  echo "ai-official-chat-smoke: FAILED" >&2
  cat "${tmp}/xvfb.log" >&2 || true
  cat "${tmp}/app.log" >&2 || true
  cat "${tmp}/data/ai/ai.log" >&2 || true
  cat "${tmp}/mock.err" >&2 || true
  exit 1
fi
if grep -Rqs 'MOCK-QUOTA-ANSWER' "${tmp}/data/ai/dsh-home/sessions" 2>/dev/null; then
  :
else
  echo "ai-official-chat-smoke: session does not contain the mock answer" >&2
  exit 1
fi
if ! grep -q '官方额度已用尽' "${tmp}/data/ai/ai.log"; then
  echo "ai-official-chat-smoke: official quota failure not logged" >&2
  cat "${tmp}/data/ai/ai.log" >&2 || true
  exit 1
fi

python3 - "${port}" "${tmp}/data/ai/device-token" <<'PY'
import json
import os
import stat
import sys
import urllib.request

port = int(sys.argv[1])
token_path = sys.argv[2]
assert os.path.isfile(token_path)
assert stat.S_IMODE(os.stat(token_path).st_mode) == 0o600
with urllib.request.urlopen(f"http://127.0.0.1:{port}/__mock/stats") as response:
    stats = json.load(response)
counts = stats["counts"]
assert counts.get("/v1/chat/completions") == 2, counts
assert counts.get("/api/device/register", 0) >= 1, counts
assert counts.get("/v1/models", 0) >= 1, counts
assert counts.get("/api/me", 0) >= 1, counts
assert stats.get("registered_tokens", 0) >= 1, stats
assert stats.get("bound") is True, stats
print("ai-official-chat-smoke: DSH answered through the official source using the device token")
print("ai-official-chat-smoke: quota 429 surfaced the backend reason with exactly one attempt")
PY
echo "ai-official-chat-smoke: PASSED"
