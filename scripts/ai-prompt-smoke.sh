#!/usr/bin/env bash
# Real-DSH prompt plugin check: enabled, disabled, and missing.
#
# Uses the host profile generator (ft_ai_profile_tool) and the mock model.
# For each state it runs a real DSH session and verifies the system prompt
# sections and the exact model-visible Liuguang tool set.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_AI_DEBUG_BUILD_DIR:-${root}/build/debug}"
profile_tool="${FT_AI_PROFILE_TOOL:-${build_dir}/tests/ft_ai_profile_tool}"
runtime_source="${FT_AI_RUNTIME_SOURCE:-${LIUGUANG_DATA_DIR:-${XDG_DATA_HOME:-${HOME}/.local/share}/liuguang}/ai/dsh-runtime}"
node_bin="${FT_AI_NODE:-${runtime_source}/node}"
dsh_bin="${runtime_source}/dsh/lib/bin.js"

for file in "${profile_tool}" "${node_bin}" "${dsh_bin}"; do
  if [[ ! -e "${file}" ]]; then
    echo "ai-prompt-smoke: missing ${file}" >&2
    echo "ai-prompt-smoke: build debug tests and run scripts/prepare-ai-runtime.sh first" >&2
    exit 1
  fi
done
if ! command -v python3 >/dev/null 2>&1; then
  echo "ai-prompt-smoke: python3 is required" >&2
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
    echo "ai-prompt-smoke: kept ${tmp}"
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
dsh_home="${data}/ai/dsh-home"
mkdir -p "${data}/ai"
ln -s "${runtime_source}" "${data}/ai/dsh-runtime"

python3 "${root}/tests/ai/mock_openai_server.py" \
  --port "${port}" --no-tool --model mock-model --log "${tmp}/requests.jsonl" \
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

export DSH_HOME="${dsh_home}"
export LIUGUANG_AI_API_KEY="prompt-smoke-key"
unset DEEPSEEK_API_KEY OPENAI_API_KEY ANTHROPIC_API_KEY GEMINI_API_KEY GOOGLE_API_KEY
unset OPENROUTER_API_KEY MOONSHOT_API_KEY ZAI_API_KEY XAI_API_KEY
env_prefix=(env -u DSH_PROFILE -u DSH_PROFILE_DIR -u DSH_INSTALL_DIR)

run_case() {
  local label="$1"
  "${env_prefix[@]}" "${profile_tool}" "${data}" overlay \
    "http://127.0.0.1:${port}/v1" mock-model >"${tmp}/${label}-profile.out" \
    2>"${tmp}/${label}-profile.err"

  if ! timeout 90 "${node_bin}" "${dsh_bin}" --profile liuguang \
      --patch "${data}/ai/run/model-patch.json" --json --approval-policy never \
      <<<"只回复：验证完成。" >"${tmp}/${label}.jsonl" 2>"${tmp}/${label}.err"; then
    echo "ai-prompt-smoke: DSH failed for ${label}" >&2
    cat "${tmp}/${label}.err" >&2 || true
    exit 1
  fi
  local session_id
  session_id="$(python3 - "${tmp}/${label}.jsonl" <<'PY'
import json, sys
for line in open(sys.argv[1], encoding="utf-8"):
    row = json.loads(line)
    if row.get("type") == "session":
        print(row["sessionId"])
        break
PY
)"
  local session_file
  session_file="$(find "${dsh_home}/sessions" -path "*${session_id}*" \
    -name 'session.v4.jsonl' | head -n 1)"
  if [[ -z "${session_file}" || ! -f "${session_file}" ]]; then
    echo "ai-prompt-smoke: no plaintext session log for ${label}" >&2
    find "${dsh_home}/sessions" -type f >&2 || true
    exit 1
  fi

  python3 - "${session_file}" "${label}" "${tmp}" <<'PY'
import json
import pathlib
import sys

session_file, label, tmp = sys.argv[1], sys.argv[2], pathlib.Path(sys.argv[3])
rows = [json.loads(line) for line in open(session_file, encoding="utf-8") if line.strip()]
system = next(row for row in rows if row.get("type") == "system/message")["data"]["message"]
source = system.get("source", {})
sections = [section["name"] for section in source.get("sections", [])]
text = json.dumps(system, ensure_ascii=False)
if text.count("你是流光（Liuguang）的刷机助手") != 1:
    raise SystemExit(f"{label}: expected exactly one role prompt, sections={sections}")
if "You are an AI agent powered by DeepSeek Harness." in text:
    raise SystemExit(f"{label}: harness identity is still present")
if "快照" not in text:
    raise SystemExit(f"{label}: the device context is not described as a snapshot")
if label == "enabled" and "liuguang_device_state 实时重读" not in text:
    raise SystemExit(f"{label}: live device re-read instruction is missing")
if label in ("disabled", "missing") and "必须先调用 liuguang_device_state 重新读取" not in text:
    raise SystemExit(f"{label}: live device re-read fallback instruction is missing")

if label == "enabled":
    expected = ["liuguang:assistant-instructions"]
    if "deployment:persona-prefix" in sections:
        raise SystemExit(f"{label}: host personaPrefix is duplicated: {sections}")
elif label in ("disabled", "missing"):
    expected = ["deployment:persona-prefix"]
    if "liuguang:assistant-instructions" in sections:
        raise SystemExit(f"{label}: prompt plugin section is still present")
else:
    raise SystemExit(f"unknown label {label}")
if sections != expected:
    raise SystemExit(f"{label}: sections={sections}, expected={expected}")

header = next(row for row in rows if row.get("type") == "request/header")
tools = sorted(tool["name"] for tool in header["data"]["header"].get("tools", []))
required = sorted([
    "liuguang_device_state", "liuguang_parse_package", "liuguang_recent_logs",
    "liuguang_backup", "liuguang_flash", "liuguang_erase", "liuguang_reboot",
])
if tools != required:
    raise SystemExit(f"{label}: model-visible tools changed: {tools}")
(tmp / f"tools-{label}.txt").write_text("\n".join(tools) + "\n", encoding="utf-8")
print(f"{label}: sections={sections} tools={len(tools)}")
PY

  if [[ "${label}" == "missing" ]]; then
    python3 - "${dsh_home}/profiles/liuguang/package.json" <<'PY'
import json
import sys
bundles = json.load(open(sys.argv[1], encoding="utf-8"))["dsh"]["profile"]["bundles"]
if "liuguang-dsh-assistant-prompt" in bundles:
    raise SystemExit("missing state still lists the uninstalled prompt bundle")
PY
  fi
  if grep -q "did not activate" "${tmp}/${label}.err"; then
    echo "ai-prompt-smoke: DSH reported inactive profile entries for ${label}" >&2
    cat "${tmp}/${label}.err" >&2
    exit 1
  fi
}

"${profile_tool}" "${data}" prompt on >"${tmp}/enabled-setup.out"
run_case enabled

"${profile_tool}" "${data}" prompt off >"${tmp}/disabled-setup.out"
run_case disabled

"${profile_tool}" "${data}" prompt on >"${tmp}/missing-setup.out"
rm -rf "${dsh_home}/profiles/liuguang/node_modules/liuguang-dsh-assistant-prompt"
mkdir -p "${data}/ai/run"
# Make the packaged prompt source intentionally unavailable. The host must
# remove the uninstalled bundle and fall back to the built-in prompt.
LIUGUANG_AI_PROMPT_BUNDLE="${tmp}/does-not-exist" \
  "${profile_tool}" "${data}" ensure >"${tmp}/missing-ensure.out" \
  2>"${tmp}/missing-ensure.err" || true
LIUGUANG_AI_PROMPT_BUNDLE="${tmp}/does-not-exist" \
  run_case missing

cmp "${tmp}/tools-enabled.txt" "${tmp}/tools-disabled.txt"
cmp "${tmp}/tools-enabled.txt" "${tmp}/tools-missing.txt"
echo "ai-prompt-smoke: enabled/disabled/missing prompt states verified with real DSH"
echo "ai-prompt-smoke: the model-visible tool set is unchanged across all three states"
