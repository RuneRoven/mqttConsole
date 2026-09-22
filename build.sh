#!/usr/bin/env bash
set -e
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# First argument, if it doesn't start with '-', is the build directory.
# Default: <source>/build. Anything else (e.g. -DCMAKE_INSTALL_PREFIX=...)
# is passed straight through to `cmake` configure.
BUILD_DIR="$SCRIPT_DIR/build"
if [[ $# -gt 0 && "$1" != -* ]]; then
    BUILD_DIR="$1"
    shift
fi

cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" "$@"
cmake --build "$BUILD_DIR" -j"$(nproc)"
echo "$BUILD_DIR" > "$SCRIPT_DIR/.last_build_dir"
