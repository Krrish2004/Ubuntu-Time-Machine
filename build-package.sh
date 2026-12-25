#!/bin/bash
# Builds the engine and the app, runs the tests, and creates a .deb in out/.
# Usage: ./build-package.sh [--core-only] [--no-tests]
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

core_only=0 tests=1
for arg in "$@"; do
    case $arg in
        --core-only) core_only=1 ;;
        --no-tests) tests=0 ;;
        *) sed -n '2,3p' "$0"; exit 2 ;;
    esac
done
for tool in cmake g++ dpkg-shlibdeps python3 $([ $core_only = 1 ] || echo npm); do
    command -v "$tool" >/dev/null || { echo "Missing: $tool. See INSTALLATION.md for the packages to install." >&2; exit 1; }
done

out=$PWD/out app=
if [ $core_only = 0 ]; then
    app=$out/app
    # npm fetches the Electron build for this computer's processor.
    [ -e src/gui/node_modules/electron/dist/electron ] && [ -e src/gui/node_modules/.package-lock.json ] &&
        ! [ src/gui/package-lock.json -nt src/gui/node_modules/.package-lock.json ] || (cd src/gui && npm ci --no-audit --no-fund)
    (cd src/gui && npm run build)
    rm -rf "$app"
    mkdir -p "$app"
    cp -r src/gui/node_modules/electron/dist/. "$app"
    mv "$app/electron" "$app/ubuntu-time-machine"
    rm -f "$app/resources/default_app.asar"
    mkdir -p "$app/resources/app/assets"
    cp -r src/gui/dist src/gui/package.json "$app/resources/app"
    cp -r src/gui/assets/icons "$app/resources/app/assets"
    chmod -R u+rwX,go+rX,go-w "$app"
fi

cmake -S . -B "$out" -DCMAKE_BUILD_TYPE=Release -DUTM_GUI_DIR="$app"
cmake --build "$out" -j "$(nproc)"
[ $tests = 0 ] || ctest --test-dir "$out" --output-on-failure -j 2
(cd "$out" && cpack)
ls -lh "$out"/*.deb
