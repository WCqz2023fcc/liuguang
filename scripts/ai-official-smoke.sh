#!/usr/bin/env bash
# Official quota source end-to-end check against the local mock server.
# Covers device registration, device-token persistence, /v1/models, /api/me,
# GitHub start/poll/unbind, 429 handling, 503 responses, token invalidation with
# re-registration, an unreachable service, and the daily GitHub-login gate
# (unbound chat blocked, login unlocks chat, unbind re-blocks, 401/429 guidance).
# No real server or token is used.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tool="${FT_AI_OFFICIAL_TOOL:-}"
if [[ -z "${tool}" ]]; then
  for candidate in \
    "${root}/build/debug/tests/ft_ai_official_smoke" \
    "${root}/build/gui/tests/ft_ai_official_smoke" \
    "${root}/build/release/tests/ft_ai_official_smoke"; do
    if [[ -x "${candidate}" ]]; then
      tool="${candidate}"
      break
    fi
  done
fi
gate_tool="${FT_AI_OFFICIAL_GATE_TOOL:-}"
if [[ -z "${gate_tool}" ]]; then
  for candidate in \
    "${root}/build/debug/tests/ft_ai_official_gate_smoke" \
    "${root}/build/gui/tests/ft_ai_official_gate_smoke" \
    "${root}/build/release/tests/ft_ai_official_gate_smoke"; do
    if [[ -x "${candidate}" ]]; then
      gate_tool="${candidate}"
      break
    fi
  done
fi
if [[ -z "${tool}" || ! -x "${tool}" ]]; then
  echo "ai-official-smoke: ft_ai_official_smoke not found; build debug tests" >&2
  echo "ai-official-smoke: (Qt 6 Core/Network is required for this tool)" >&2
  exit 1
fi
if [[ -z "${gate_tool}" || ! -x "${gate_tool}" ]]; then
  echo "ai-official-smoke: ft_ai_official_gate_smoke not found; build debug tests" >&2
  echo "ai-official-smoke: (Qt 6 Core/Network/Gui/Concurrent is required for this tool)" >&2
  exit 1
fi
if ! command -v python3 >/dev/null 2>&1; then
  echo "ai-official-smoke: required tool not found: python3" >&2
  exit 1
fi

tmp="$(mktemp -d)"
mock_pid=""
cleanup() {
  if [[ -n "${mock_pid}" ]]; then
    kill "${mock_pid}" 2>/dev/null || true
  fi
  if [[ "${FT_KEEP_TMP:-0}" == "1" ]]; then
    echo "ai-official-smoke: kept ${tmp}"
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

python3 "${root}/tests/ai/mock_liuguang_server.py" \
  --port "${port}" --github-polls-to-bind 2 --retry-after 1 \
  >"${tmp}/mock.out" 2>"${tmp}/mock.err" &
mock_pid=$!
ready=0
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
    ready=1
    break
  fi
  sleep 0.1
done
if [[ "${ready}" -ne 1 ]]; then
  echo "ai-official-smoke: mock server did not start" >&2
  cat "${tmp}/mock.err" >&2 || true
  exit 1
fi

data="${tmp}/data"
mkdir -p "${data}"
status=0
if ! timeout 120 "${tool}" --mode mock \
    --base-url "http://127.0.0.1:${port}/v1" \
    --data-dir "${data}" >"${tmp}/tool.out" 2>"${tmp}/tool.err"; then
  status=1
fi
cat "${tmp}/tool.out" || true
if [[ "${status}" -ne 0 ]]; then
  echo "ai-official-smoke: FAILED" >&2
  cat "${tmp}/tool.err" >&2 || true
  cat "${tmp}/mock.err" >&2 || true
  exit 1
fi

if ! timeout 120 "${gate_tool}" --base-url "http://127.0.0.1:${port}/v1" \
    --data-dir "${tmp}/gate-data" >"${tmp}/gate.out" 2>"${tmp}/gate.err"; then
  echo "ai-official-smoke: gate checks FAILED" >&2
  cat "${tmp}/gate.out" >&2 || true
  cat "${tmp}/gate.err" >&2 || true
  cat "${tmp}/mock.err" >&2 || true
  exit 1
fi
cat "${tmp}/gate.out" || true

if [[ ! -f "${data}/ai/device-token" ]]; then
  echo "ai-official-smoke: device-token was not persisted" >&2
  exit 1
fi
if [[ "$(stat -c '%a' "${data}/ai/device-token")" != "600" ]]; then
  echo "ai-official-smoke: device-token permissions are not 0600" >&2
  exit 1
fi
echo "ai-official-smoke: PASSED"
