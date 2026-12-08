#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
mode="${1:-debug}"
if [[ ! -f CMakeLists.txt ]]; then echo 'CMake project not initialized; no tests run.' >&2; exit 2; fi
case "$mode" in
 debug) type=Debug; flags=;;
 release) type=Release; flags=;;
 sanitize) type=Debug; flags='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer';;
 *) echo 'Usage: tools/aer-check.sh [debug|release|sanitize]' >&2; exit 2;;
esac
# Use a dedicated build dir per compiler and mode. Never clean user files.
cc_tag="$(printf '%s' "${CC:-cc}" | tr -c '[:alnum:]_-' '_')"
build="build/aer-${mode}-${cc_tag}"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE="$type" \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_OBJC_FLAGS=$flags" --no-warn-unused-cli
cmake --build "$build"
ctest --test-dir "$build" --output-on-failure --no-tests=error
