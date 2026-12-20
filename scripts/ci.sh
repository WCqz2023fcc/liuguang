#!/usr/bin/env bash
set -euo pipefail

presets=("$@")
if [[ ${#presets[@]} -eq 0 ]]; then
  presets=(debug release asan)
fi

for preset in "${presets[@]}"; do
  echo "==> cmake --preset ${preset}"
  cmake --preset "${preset}"
  echo "==> cmake --build --preset ${preset}"
  cmake --build --preset "${preset}"
  echo "==> ctest --preset ${preset}"
  ctest --preset "${preset}" --output-on-failure
done
