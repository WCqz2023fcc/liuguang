#!/usr/bin/env bash
# Cloud-sharing client check against the local mock server.
# Covers unbound login_required, device auto-registration, recipe upload/list/
# fetch/delete (including 404 and invalid code), diagnostics upload/fetch by
# receipt (including 404, non-ZIP and invalid receipt), forced 429 active-limit
# and rate-limit messages, and 401 invalid token handling.
# No real server or token is used.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tool="${FT_AI_SHARE_TOOL:-}"
if [[ -z "${tool}" ]]; then
  for candidate in \
    "${root}/build/debug/tests/ft_ai_share_smoke" \
    "${root}/build/gui/tests/ft_ai_share_smoke" \
    "${root}/build/release/tests/ft_ai_share_smoke"; do
    if [[ -x "${candidate}" ]]; then
      tool="${candidate}"
      break
    fi
  done
fi
if [[ -z "${tool}" || ! -x "${tool}" ]]; then
  echo "ai-share-smoke: ft_ai_share_smoke not found; build debug tests" >&2
  echo "ai-share-smoke: (Qt 6 Core/Network is required for this tool)" >&2
  exit 1
fi
if ! command -v python3 >/dev/null 2>&1; then
  echo "ai-share-smoke: required tool not found: python3" >&2
  exit 1
fi

tmp="$(mktemp -d)"
mock_pid=""
cleanup() {
  if [[ -n "${mock_pid}" ]]; then
    kill "${mock_pid}" 2>/dev/null || true
  fi
  if [[ "${FT_KEEP_TMP:-0}" == "1" ]]; then
    echo "ai-share-smoke: kept ${tmp}"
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
  --port "${port}" --github-polls-to-bind 1 --retry-after 1 \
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
  echo "ai-share-smoke: mock server did not start" >&2
  cat "${tmp}/mock.err" >&2 || true
  exit 1
fi

data="${tmp}/data"
mkdir -p "${data}"
if ! timeout 120 "${tool}" --base-url "http://127.0.0.1:${port}/v1" \
    --data-dir "${data}" >"${tmp}/tool.out" 2>"${tmp}/tool.err"; then
  echo "ai-share-smoke: FAILED" >&2
  cat "${tmp}/tool.out" >&2 || true
  cat "${tmp}/tool.err" >&2 || true
  cat "${tmp}/mock.err" >&2 || true
  exit 1
fi
cat "${tmp}/tool.out" || true
if [[ ! -f "${data}/ai/device-token" ]]; then
  echo "ai-share-smoke: device-token was not persisted" >&2
  exit 1
fi
if [[ "$(stat -c '%a' "${data}/ai/device-token")" != "600" ]]; then
  echo "ai-share-smoke: device-token permissions are not 0600" >&2
  exit 1
fi
echo "ai-share-smoke: PASSED"
