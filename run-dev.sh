#!/bin/bash
# Builds the engine and starts the app from the source tree.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
cmake -S . -B out -DCMAKE_BUILD_TYPE=Debug
cmake --build out -j "$(nproc)"
[ "${1:-}" = --core-only ] && exit
cd src/gui
[ -e node_modules/electron/dist/electron ] || npm ci
npm run build
exec npm start
