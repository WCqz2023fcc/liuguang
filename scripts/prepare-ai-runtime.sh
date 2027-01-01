#!/usr/bin/env bash
# Provision the DSH runtime used by Liuguang's AI assistant.
#
# The runtime is copied under Liuguang's own data directory, so the app never
# invokes a user-installed `dsh` and never reads ~/.dsh. This script is for
# source/development builds; release packaging must ship an equivalent runtime
# (including a self-contained Node executable) inside the package.
#
# Usage:
#   scripts/prepare-ai-runtime.sh [--source <@deepseek-ai/dsh package dir>]
#                                 [--node <node executable>]
#                                 [--data-dir <Liuguang data dir>]
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
data_dir="${LIUGUANG_DATA_DIR:-${XDG_DATA_HOME:-${HOME}/.local/share}/liuguang}"
source_dir="${DSH_PACKAGE_DIR:-}"
node_bin="${NODE_BIN:-}"

usage() {
  sed -n '2,12p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --source)
      source_dir="${2:?--source needs a directory}"
      shift 2
      ;;
    --node)
      node_bin="${2:?--node needs a path}"
      shift 2
      ;;
    --data-dir)
      data_dir="${2:?--data-dir needs a path}"
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "prepare-ai-runtime: unknown argument: $1" >&2
      usage >&2
      exit 2
      ;;
  esac
done

if [[ -z "${source_dir}" ]]; then
  if ! npm_root="$(npm root -g 2>/dev/null)"; then
    echo "prepare-ai-runtime: cannot determine the global npm root; pass --source" >&2
    exit 1
  fi
  source_dir="${npm_root}/@deepseek-ai/dsh"
fi
if [[ ! -f "${source_dir}/package.json" ||
      ! -f "${source_dir}/lib/bin.js" ]]; then
  echo "prepare-ai-runtime: ${source_dir} is not a @deepseek-ai/dsh package" >&2
  exit 1
fi
if [[ -z "${node_bin}" ]]; then
  node_bin="$(command -v node || true)"
fi
if [[ -z "${node_bin}" || ! -x "${node_bin}" ]]; then
  echo "prepare-ai-runtime: node executable not found; pass --node" >&2
  exit 1
fi

if [[ -e "${data_dir}" ]]; then
  data_dir="$(cd "${data_dir}" && pwd)"
fi
source_dir="$(cd "${source_dir}" && pwd)"
runtime_dir="${data_dir}/ai/dsh-runtime"
case "${runtime_dir}/" in
  "${source_dir}/"*)
    echo "prepare-ai-runtime: refusing to write the runtime inside its source directory" >&2
    exit 1
    ;;
esac
case "${source_dir}/" in
  "${runtime_dir}/"*)
    echo "prepare-ai-runtime: refusing to copy a source that lives inside the runtime directory" >&2
    exit 1
    ;;
esac

mkdir -p "${runtime_dir}/dsh"

echo "prepare-ai-runtime: copying DSH from ${source_dir}"
if command -v rsync >/dev/null 2>&1; then
  rsync -a --delete "${source_dir}/" "${runtime_dir}/dsh/"
else
  rm -rf "${runtime_dir}/dsh"
  mkdir -p "${runtime_dir}/dsh"
  cp -a "${source_dir}/." "${runtime_dir}/dsh/"
fi
echo "prepare-ai-runtime: copying Node from ${node_bin}"
install -m 0755 "${node_bin}" "${runtime_dir}/node"

echo
echo "Runtime ready under ${runtime_dir}"
echo "Liuguang reads its DSH profile and sessions from ${data_dir}/ai/dsh-home"
echo "The user's own DSH installation and ~/.dsh are not used"
