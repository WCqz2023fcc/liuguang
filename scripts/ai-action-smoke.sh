#!/usr/bin/env bash
# End-to-end AI write-action safety check (real DSH runtime + mock model + fake ADB):
#   1. normal write (liuguang_reboot): one click in AiRiskDialog executes it and
#      waits for the same serial to leave and re-enter ADB;
#   2. high-risk write (liuguang_flash): closing the dialog cancels without executing;
#   3. high-risk write: a single click on “确认” enters the backend mode wait
#      (risk level and warning text stay visible; no typed phrase is required);
#      the fake device never reaches Fastboot, so the configurable short wait
#      reports the serial and Fastboot target without flashing.
# No real device, flash or model is used.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_GUI_BUILD_DIR:-${root}/build/gui}"
gui="${build_dir}/ft-gui"
runtime_source="${FT_AI_RUNTIME_SOURCE:-${LIUGUANG_DATA_DIR:-${XDG_DATA_HOME:-${HOME}/.local/share}/liuguang}/ai/dsh-runtime}"

for tool in xvfb-run xdotool import python3; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "ai-action-smoke: required tool not found: ${tool}" >&2
    exit 1
  fi
done
if [[ ! -x "${gui}" ]]; then
  echo "ai-action-smoke: ${gui} not found; build the GUI preset first" >&2
  exit 1
fi
if [[ ! -f "${runtime_source}/node" ||
      ! -f "${runtime_source}/dsh/lib/bin.js" ]]; then
  echo "ai-action-smoke: DSH runtime not found at ${runtime_source}" >&2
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
    echo "ai-action-smoke: kept ${tmp}"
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
printf 'ai-action-smoke-key' >"${data}/ai/api-key.txt"
chmod 600 "${data}/ai/api-key.txt"
printf 'not a real image\n' >"${data}/ai/workspace/boot.img"
cat >"${tmp}/fake_fastboot.sh" <<'EOF'
#!/bin/sh
exit 0
EOF
chmod +x "${tmp}/fake_fastboot.sh"

tool_sequence="$(python3 - "${data}/ai/workspace/boot.img" <<'PY'
import json, sys
print(json.dumps([
    {"tool": "liuguang_reboot", "arguments": {"target": "system"}},
    {"tool": "liuguang_flash", "arguments": {"partition": "boot", "image": sys.argv[1]}},
    {"tool": "liuguang_flash", "arguments": {"partition": "boot", "image": sys.argv[1]}},
], ensure_ascii=False))
PY
)"
python3 "${root}/tests/ai/mock_openai_server.py" \
  --port "${port}" --log "${tmp}/requests.jsonl" --model mock-model \
  --tool-sequence "${tool_sequence}" \
  >"${tmp}/mock.out" 2>"${tmp}/mock.err" &
mock_pid=$!
for _ in $(seq 1 50); do
  if python3 - "${port}" <<'PY' >/dev/null 2>&1
import socket, sys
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

cat >"${tmp}/inner.sh" <<EOF
#!/usr/bin/env bash
set -euo pipefail
export QT_QPA_PLATFORM=xcb
export QT_IM_MODULE=plain
export QT_IM_MODULES=plain
export GTK_IM_MODULE=plain
export CLUTTER_IM_MODULE=plain
export XMODIFIERS=@im=none
export LIUGUANG_DATA_DIR="${data}"
export LIUGUANG_AI_WAIT_TIMEOUT_MS="\${LIUGUANG_AI_WAIT_TIMEOUT_MS:-3000}"
export LIUGUANG_AI_WAIT_POLL_MS="\${LIUGUANG_AI_WAIT_POLL_MS:-100}"
export FT_FAKE_ADB_STATE_DIR="${tmp}/adb-state"
export FT_FAKE_ADB_REBOOT_MS="1000"
mkdir -p "${tmp}/adb-state"
tool_log="${data}/ai/tool-calls.jsonl"
"${gui}" --adb-path "${root}/tests/gui/fake_adb.sh" \\
  --fastboot-path "${tmp}/fake_fastboot.sh" --size 1280x800 \\
  >"${tmp}/app.log" 2>&1 &
app_pid=\$!
cleanup_app() { kill "\${app_pid}" 2>/dev/null || true; }
trap cleanup_app EXIT

app_log="${tmp}/app.log"
wait_for_window() {
  for _ in \$(seq 1 80); do
    if xdotool search --name '流光' >/dev/null 2>&1; then
      sleep 1.2
      return 0
    fi
    sleep 0.25
  done
  return 1
}
focus_window() {
  local wid
  wid="\$(xdotool search --name '流光' 2>/dev/null | head -1 || true)"
  if [[ -n "\${wid}" ]]; then
    xdotool windowfocus "\${wid}" 2>/dev/null || true
  fi
}
count_tool_events() {
  python3 - "\${tool_log}" "\$1" <<'PY'
import json, sys
path, kind = sys.argv[1], sys.argv[2]
try:
    rows = [json.loads(line) for line in open(path, encoding="utf-8") if line.strip()]
except FileNotFoundError:
    print(0)
    raise SystemExit
print(sum(1 for row in rows if row.get("kind") == kind))
PY
}
wait_for_tool_events() {
  local kind="\$1" count="\$2"
  for _ in \$(seq 1 160); do
    if [[ "\$(count_tool_events "\${kind}")" -ge "\${count}" ]]; then
      return 0
    fi
    sleep 0.5
  done
  return 1
}
wait_ai_idle() {
  # The mock model answers immediately after the tool result; give DSH time to
  # finish the final answer and re-enable the input field.
  sleep 2.2
}
send_message() {
  focus_window
  xdotool mousemove 600 724 click 1
  sleep 0.5
  xdotool type --delay 5 "\$1"
  xdotool key Return
}

wait_for_window || { echo "ai-action-smoke: main window did not appear" >&2; exit 1; }
focus_window
sleep 0.5
xdotool mousemove 100 220 click 1
sleep 1.2
import -window root "${tmp}/ai-page.png" || true
send_message 'first reboot request'
wait_for_tool_events tool_call 1
sleep 1.2
import -window root "${tmp}/dialog-normal.png" || true
# Normal write: exactly one click confirms it (no checkbox, no typed phrase).
xdotool mousemove 906 568 click 1
wait_for_tool_events tool_result 1
wait_ai_idle
sleep 0.6
import -window root "${tmp}/after-normal-confirm.png" || true

# High-risk turn 2: closing the dialog must cancel without executing.
send_message 'second flash request'
wait_for_tool_events tool_call 2
sleep 1.2
import -window root "${tmp}/dialog-high-risk.png" || true
xdotool key Escape
wait_for_tool_events tool_result 2
wait_ai_idle
sleep 0.6

# High-risk turn 3: one click on “确认” enters the backend mode wait; the fake
# device never reaches Fastboot, so the wait times out without flashing.
send_message 'third flash request'
wait_for_tool_events tool_call 3
sleep 1.2
import -window root "${tmp}/dialog-high-risk-2.png" || true
xdotool mousemove 906 568 click 1
wait_for_tool_events tool_result 3
sleep 1
import -window root "${tmp}/dialog-confirmed.png" || true
kill "\${app_pid}" 2>/dev/null || true
wait "\${app_pid}" 2>/dev/null || true
EOF
chmod +x "${tmp}/inner.sh"

status=0
if ! timeout 180 xvfb-run -a -s '-screen 0 1280x800x24' bash "${tmp}/inner.sh" \
    >"${tmp}/xvfb.log" 2>&1; then
  status=1
fi

tool_log="${data}/ai/tool-calls.jsonl"
if [[ "${status}" -ne 0 ]] || [[ ! -f "${tool_log}" ]]; then
  echo "ai-action-smoke: FAILED" >&2
  cat "${tmp}/xvfb.log" >&2 || true
  cat "${tmp}/app.log" >&2 || true
  exit 1
fi

if ! python3 - "${tool_log}" <<'PY'
import json, sys
rows = [json.loads(line) for line in open(sys.argv[1], encoding="utf-8") if line.strip()]
calls = [row for row in rows if row.get("kind") == "tool_call"]
results = [row for row in rows if row.get("kind") == "tool_result"]
assert len(calls) >= 3, f"expected three tool calls, got {len(calls)}"
assert len(results) >= 3, f"expected three tool results, got {len(results)}"
normal, cancelled, high_risk = results[0], results[1], results[2]
assert "用户取消" not in normal.get("result", ""), normal
assert normal.get("status") == "completed", normal
assert "system" in normal.get("result", ""), normal
assert '"tool": "liuguang_reboot"' in normal.get("result", ""), normal
assert "用户取消" in cancelled.get("result", ""), cancelled
assert cancelled.get("status") == "error", cancelled
assert "用户取消" not in high_risk.get("result", ""), high_risk
assert ("fastboot" in high_risk.get("result", "")
        or "state" in high_risk.get("result", "")
        or "状态" in high_risk.get("result", "")), high_risk
print("normal result:", normal.get("result"))
print("cancel result:", cancelled.get("result"))
print("high-risk result:", high_risk.get("result"))
PY
then
  echo "ai-action-smoke: FAILED: tool result audit" >&2
  cat "${tool_log}" >&2
  exit 1
fi
if grep -q "Flash completed" "${tmp}/app.log"; then
  echo "ai-action-smoke: unexpected real flash completion on the fake device" >&2
  exit 1
fi
if [[ "$(wc -l < "${tmp}/requests.jsonl")" -lt 3 ]]; then
  echo "ai-action-smoke: expected three model turns (normal, cancel, high-risk)" >&2
  exit 1
fi

echo "ai-action-smoke: normal AI write executed after a single confirm click"
echo "ai-action-smoke: cancelled high-risk action was not executed"
echo "ai-action-smoke: high-risk action entered backend mode wait after one confirm click and timed out without flashing"
