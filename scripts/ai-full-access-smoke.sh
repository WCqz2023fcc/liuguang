#!/usr/bin/env bash
# Real-DSH check for the Full file-access level: the runtime's file/shell tools
# are enabled and danger-full-access allows a command to write outside the
# workspace. No real model is called.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_AI_DEBUG_BUILD_DIR:-${root}/build/debug}"
profile_tool="${FT_AI_PROFILE_TOOL:-${build_dir}/tests/ft_ai_profile_tool}"
runtime_source="${FT_AI_RUNTIME_SOURCE:-${LIUGUANG_DATA_DIR:-${XDG_DATA_HOME:-${HOME}/.local/share}/liuguang}/ai/dsh-runtime}"
node_bin="${FT_AI_NODE:-${runtime_source}/node}"
dsh_bin="${runtime_source}/dsh/lib/bin.js"

for file in "${profile_tool}" "${node_bin}" "${dsh_bin}"; do
  if [[ ! -e "${file}" ]]; then
    echo "ai-full-access-smoke: missing ${file}" >&2
    echo "ai-full-access-smoke: build debug tests and run scripts/prepare-ai-runtime.sh first" >&2
    exit 1
  fi
done
if ! command -v python3 >/dev/null 2>&1; then
  echo "ai-full-access-smoke: python3 is required" >&2
  exit 1
fi

tmp="$(mktemp -d)"
mock_pid=""
cleanup() {
  if [[ -n "${mock_pid}" ]]; then
    kill "${mock_pid}" 2>/dev/null || true
  fi
  if [[ "${FT_KEEP_TMP:-0}" == "1" ]]; then
    echo "ai-full-access-smoke: kept ${tmp}"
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
marker="LIUGUANG_FULL_ACCESS_OK"
outside_file="${tmp}/full-access-result.txt"
tool_arguments="$(python3 - "${outside_file}" "${marker}" <<'PY'
import json
import sys
path, marker = sys.argv[1], sys.argv[2]
print(json.dumps({"command": "echo " + marker + " > " + path + " && cat " + path}))
PY
)"

mkdir -p "${tmp}/data/ai"
ln -s "${runtime_source}" "${tmp}/data/ai/dsh-runtime"
"${profile_tool}" "${tmp}/data" ensure >"${tmp}/profile.out" 2>"${tmp}/profile.err"
"${profile_tool}" "${tmp}/data" overlay "http://127.0.0.1:${port}/v1" mock-model full \
  >"${tmp}/overlay.out" 2>"${tmp}/overlay.err"

python3 "${root}/tests/ai/mock_openai_server.py" \
  --port "${port}" --log "${tmp}/requests.jsonl" --model mock-model \
  --tool bash --tool-arguments "${tool_arguments}" \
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

status=0
if ! env DSH_HOME="${tmp}/data/ai/dsh-home" \
    LIUGUANG_AI_ACCESS_LEVEL=full \
    LIUGUANG_AI_API_KEY="full-access-smoke-key" \
    LIUGUANG_AI_BRIDGE_URL="http://127.0.0.1:1" \
    LIUGUANG_AI_BRIDGE_TOKEN="unused-bridge-token" \
    timeout 120 "${node_bin}" "${dsh_bin}" --profile liuguang \
      --patch "${tmp}/data/ai/run/model-patch.json" --json \
      --permission-mode danger-full-access --approval-policy never \
      <<<"运行一个本地命令验证完全权限。" \
      >"${tmp}/run.jsonl" 2>"${tmp}/run.err"; then
  status=1
fi

if [[ "${status}" -ne 0 ]] || [[ ! -f "${outside_file}" ]] ||
    ! grep -q "${marker}" "${outside_file}"; then
  echo "ai-full-access-smoke: FAILED" >&2
  echo '--- DSH stderr ---' >&2
  cat "${tmp}/run.err" >&2 || true
  echo '--- DSH events ---' >&2
  tail -20 "${tmp}/run.jsonl" >&2 || true
  exit 1
fi

python3 - "${tmp}/requests.jsonl" "${tmp}/run.jsonl" "${marker}" <<'PY'
import json
import sys

requests_path, events_path, marker = sys.argv[1:4]
requests = [json.loads(line) for line in open(requests_path, encoding="utf-8") if line.strip()]
first = requests[0]
tools = sorted(tool["function"]["name"] for tool in first.get("tools", []))
for required in ("bash", "read", "write", "liuguang_flash", "liuguang_device_state"):
    assert required in tools, f"missing tool {required}: {tools}"
assert len(tools) > 7, "Full access did not expose the runtime file/shell tools"

events = [json.loads(line) for line in open(events_path, encoding="utf-8") if line.strip()]
result = next(event for event in events if event.get("type") == "tool_result")
assert result.get("status") == "completed", result
assert marker in result.get("result", ""), result
print(f"ai-full-access-smoke: tools={len(tools)}; danger-full-access shell wrote outside workspace")
PY

if grep -q "did not activate" "${tmp}/run.err"; then
  echo "ai-full-access-smoke: DSH reported inactive profile entries" >&2
  cat "${tmp}/run.err" >&2
  exit 1
fi

echo "ai-full-access-smoke: Full access enabled runtime file/shell tools with danger-full-access"
