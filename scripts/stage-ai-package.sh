#!/usr/bin/env bash
# Put the bundled AI runtime, clean DSH home template and prompt plugin into a
# release package's ai/ directory.
#
# Usage:
#   scripts/stage-ai-package.sh <ai-dir> <runtime-dir>
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

if [[ $# -ne 2 ]]; then
  echo "usage: scripts/stage-ai-package.sh <ai-dir> <runtime-dir>" >&2
  exit 2
fi

ai_dir="$1"
runtime_dir="$2"
plugin_source="${root}/plugins/liuguang-assistant-prompt"

if [[ -z "${ai_dir}" || -z "${runtime_dir}" ]]; then
  echo "stage-ai-package: empty path" >&2
  exit 2
fi
if [[ ! -d "${runtime_dir}" ]]; then
  echo "stage-ai-package: runtime directory not found: ${runtime_dir}" >&2
  exit 1
fi
if [[ ! -f "${runtime_dir}/node" && ! -f "${runtime_dir}/node.exe" ]]; then
  echo "stage-ai-package: ${runtime_dir} does not contain node or node.exe" >&2
  exit 1
fi
if [[ ! -f "${runtime_dir}/dsh/lib/bin.js" ]]; then
  echo "stage-ai-package: ${runtime_dir} does not contain dsh/lib/bin.js" >&2
  exit 1
fi
for file in package.json index.js prompt.js cordis.patch.yml; do
  if [[ ! -f "${plugin_source}/${file}" ]]; then
    echo "stage-ai-package: prompt plugin file missing: ${plugin_source}/${file}" >&2
    exit 1
  fi
done

case "${ai_dir}" in
  /|"${HOME}"|"${root}")
    echo "stage-ai-package: refusing to replace ${ai_dir}" >&2
    exit 1
    ;;
esac

rm -rf -- "${ai_dir}"
mkdir -p \
  "${ai_dir}/dsh-home/profiles/liuguang/node_modules"
cp -a "${runtime_dir}" "${ai_dir}/dsh-runtime"
cp -a "${plugin_source}" \
  "${ai_dir}/dsh-home/profiles/liuguang/node_modules/liuguang-dsh-assistant-prompt"

cat >"${ai_dir}/dsh-home/profiles/liuguang/package.json" <<'JSON'
{
  "dsh": {
    "profile": {
      "bundles": [
        "@deepseek-ai/dsh-base",
        "@deepseek-ai/dsh-headless",
        "liuguang-dsh-assistant-prompt"
      ]
    }
  },
  "name": "dsh-profile-liuguang",
  "private": true
}
JSON

echo "stage-ai-package: staged ${ai_dir}"
