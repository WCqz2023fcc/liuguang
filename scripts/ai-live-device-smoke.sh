#!/usr/bin/env bash
# Real-time device end-to-end check:
#   1. the home/title selector polling notices ADB -> Fastboot immediately;
#   2. the injected task context is only a Fastboot snapshot;
#   3. after the user sends it, the fake device switches back to ADB, and
#      liuguang_device_state re-queries live instead of returning the cached
#      snapshot.
#
# Uses the real DSH runtime and a mock model. No real device or model is used.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_GUI_BUILD_DIR:-${root}/build/gui}"
gui="${build_dir}/ft-gui"
runtime_source="${FT_AI_RUNTIME_SOURCE:-${LIUGUANG_DATA_DIR:-${XDG_DATA_HOME:-${HOME}/.local/share}/liuguang}/ai/dsh-runtime}"

for tool in xvfb-run xdotool import python3; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "ai-live-device-smoke: required tool not found: ${tool}" >&2
    exit 1
  fi
done
if [[ ! -x "${gui}" ]]; then
  echo "ai-live-device-smoke: ${gui} not found; run cmake --preset gui && cmake --build --preset gui" >&2
  exit 1
fi
if [[ ! -f "${runtime_source}/node" ||
      ! -f "${runtime_source}/dsh/lib/bin.js" ]]; then
  echo "ai-live-device-smoke: DSH runtime not found at ${runtime_source}" >&2
  echo "ai-live-device-smoke: run scripts/prepare-ai-runtime.sh first, or set FT_AI_RUNTIME_SOURCE" >&2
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
    echo "ai-live-device-smoke: kept ${tmp}"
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
mkdir -p "${data}/ai" "${data}/ai/dsh-home" "${data}/ai/workspace"
ln -s "${runtime_source}" "${data}/ai/dsh-runtime"
cat >"${data}/ai/settings.json" <<EOF
{
  "version": 1,
  "enabled": true,
  "base_url": "http://127.0.0.1:${port}/v1",
  "model": "mock-model",
  "api_source": "byok",
  "prompt_plugin_enabled": true
}
EOF
printf 'live-device-smoke-key' >"${data}/ai/api-key.txt"
chmod 600 "${data}/ai/api-key.txt"
printf 'adb' >"${tmp}/state"

cat >"${tmp}/fake_adb.sh" <<'SH'
#!/bin/sh
state="$(cat "${FAKE_STATE_FILE}")"
case " $* " in
  *" devices -l "*)
    if [ "${state}" = "adb" ]; then
      printf 'List of devices attached\nLIVESERIAL\tdevice product:live model:LivePhone device:livecodename\n'
    else
      printf 'List of devices attached\n'
    fi
    ;;
  *" shell getprop "*)
    printf '[ro.product.model]: [LivePhone]\n'
    printf '[ro.product.device]: [livecodename]\n'
    printf '[ro.build.version.release]: [14]\n'
    printf '[ro.build.version.incremental]: [LIVE.1]\n'
    printf '[ro.boot.slot_suffix]: [_a]\n'
    printf '[ro.boot.flash.locked]: [0]\n'
    printf '[ro.soc.model]: [SM]\n'
    printf '[ro.product.cpu.abi]: [arm64-v8a]\n'
    ;;
  *" shell getenforce "*) printf 'Enforcing\n' ;;
  *" shell wm size "*) printf 'Physical size: 1080x2400\n' ;;
  *" shell uname -r "*) printf '6.1.0\n' ;;
  *" shell df -k /data "*)
    printf 'Filesystem 1K-blocks Used Available Use%% Mounted on\n'
    printf '/dev/block/dm-1 1000 500 500 50%% /data\n'
    ;;
  *" shell cat /proc/meminfo "*)
    printf 'MemTotal: 1000 kB\nMemFree: 500 kB\nMemAvailable: 500 kB\n'
    ;;
  *" shell dumpsys battery "*)
    printf 'Current Battery Service state:\n'
    printf '  status: 2\n  level: 80\n  scale: 100\n  temperature: 300\n'
    ;;
  *" shell for d in "*)
    printf '0 1000000 2000000\n'
    ;;
  *)
    printf 'fake adb: unsupported arguments: %s\n' "$*" >&2
    exit 2
    ;;
esac
SH
chmod +x "${tmp}/fake_adb.sh"

cat >"${tmp}/fake_fastboot.sh" <<'SH'
#!/bin/sh
state="$(cat "${FAKE_STATE_FILE}")"
case " $* " in
  *" devices -l "*)
    if [ "${state}" = "fastboot" ]; then
      printf 'LIVESERIAL\tfastboot\n'
    else
      printf '\n'
    fi
    ;;
  *" getvar "*)
    printf '(bootloader) current-slot: b\n' >&2
    printf '(bootloader) product: livecodename\n' >&2
    printf '(bootloader) model: LivePhone\n' >&2
    printf '(bootloader) unlocked: yes\n' >&2
    printf '(bootloader) version-os: 14\n' >&2
    printf '(bootloader) build-version: LIVE.1\n' >&2
    printf 'Finished. Total time: 0.001s\n' >&2
    ;;
  *)
    printf 'fake fastboot: unsupported arguments: %s\n' "$*" >&2
    exit 2
    ;;
esac
SH
chmod +x "${tmp}/fake_fastboot.sh"

export FAKE_STATE_FILE="${tmp}/state"
python3 "${root}/tests/ai/mock_openai_server.py" \
  --port "${port}" --log "${tmp}/requests.jsonl" --model mock-model \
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
export FAKE_STATE_FILE="${tmp}/state"
"${gui}" --adb-path "${tmp}/fake_adb.sh" \
  --fastboot-path "${tmp}/fake_fastboot.sh" --size 1280x800 \
  >"${tmp}/app.log" 2>&1 &
app_pid=\$!
cleanup_app() { kill "\${app_pid}" 2>/dev/null || true; }
trap cleanup_app EXIT

sleep 4
printf 'fastboot' > "${tmp}/state"
# At least two one-second polling intervals; if polling is broken the injected
# snapshot below remains ADB and the assertion fails.
sleep 3
import -window root "${tmp}/fastboot.png" || true

# The selected-device cache is Fastboot now; send while it is still Fastboot,
# then switch the fake device back to ADB before DSH calls the tool.
xdotool mousemove 100 220 click 1
sleep 1
xdotool mousemove 600 724 click 1
sleep 0.3
xdotool type --delay 5 'Which mode is the device in now?'
xdotool key Return
printf 'adb' > "${tmp}/state"

for _ in \$(seq 1 60); do
  if [[ -f "${data}/ai/tool-calls.jsonl" ]] &&
     grep -q 'LIVESERIAL' "${data}/ai/tool-calls.jsonl"; then
    break
  fi
  sleep 1
done
sleep 1
import -window root "${tmp}/live-answer.png" || true
kill "\${app_pid}" 2>/dev/null || true
wait "\${app_pid}" 2>/dev/null || true
INNER
chmod +x "${tmp}/inner.sh"

status=0
if ! timeout 120 xvfb-run -a -s '-screen 0 1280x800x24' bash "${tmp}/inner.sh" \
    >"${tmp}/xvfb.log" 2>&1; then
  status=1
fi

tool_log="${data}/ai/tool-calls.jsonl"
if [[ "${status}" -ne 0 || ! -f "${tool_log}" ]]; then
  echo "ai-live-device-smoke: FAILED" >&2
  cat "${tmp}/xvfb.log" >&2 || true
  cat "${tmp}/app.log" >&2 || true
  exit 1
fi

python3 - "${tool_log}" "${tmp}/requests.jsonl" <<'PY'
import json
import sys

rows = [json.loads(line) for line in open(sys.argv[1], encoding="utf-8") if line.strip()]
results = [row for row in rows if row.get("kind") == "tool_result"]
assert results, "liuguang_device_state was not called"
result = results[0].get("result", "")
assert '"mode": "fastboot"' not in result, f"tool returned the cached Fastboot snapshot: {result}"
assert '"mode": "adb"' in result, f"tool did not live-query ADB: {result}"
assert '"captured_at":' in result, "live tool result has no captured_at"

requests = [json.loads(line) for line in open(sys.argv[2], encoding="utf-8")]
assert requests, "DSH did not send a model request"
user_text = ""
for message in requests[0].get("messages", []):
    if message.get("role") != "user":
        continue
    content = message.get("content", "")
    if isinstance(content, list):
        content = "".join(
            block.get("text", "") for block in content if isinstance(block, dict)
        )
    if "<device_context>" in str(content):
        user_text = str(content)
        break
assert '"mode": "fastboot"' in user_text, "the injected task context was not the Fastboot snapshot"
print("ai-live-device-smoke: polling updated the selected device to Fastboot")
print("ai-live-device-smoke: liuguang_device_state live-queried ADB instead of the injected Fastboot snapshot")
PY
