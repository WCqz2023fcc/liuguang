#!/usr/bin/env bash
set -e
cd "$(dirname "$0")/.."
./scripts/prepare-ai-runtime.sh
cmake --build --preset gui
exec ./build/gui/ft-gui "$@"
