#!/usr/bin/env bash
# Build the native Xbox HDD title from an MSYS2 shell.
set -euo pipefail
cd "$(dirname "$0")/../.."
export NXDK_DIR="${NXDK_DIR:-/c/nxdk}"
export PATH="$NXDK_DIR/bin:/clang64/bin:/mingw64/bin:/usr/bin:$PATH"
unset INCLUDE LIB CPATH
export TMPDIR="$PWD/build/xbox/native/tmp"
mkdir -p "$TMPDIR"
export TEMP="$(cygpath -m "$TMPDIR")"
export TMP="$TEMP" PYTHONDONTWRITEBYTECODE=1
export XDK_LIB_DIR="${XDK_LIB_DIR:-C:/XDK/Xbox/lib}"
for lib in dsound.lib xapilib.lib xboxkrnl.lib; do
    if [[ ! -f "$XDK_LIB_DIR/$lib" ]]; then
        printf 'Missing Xbox audio dependency %s/%s\n' "$XDK_LIB_DIR" "$lib" >&2
        exit 1
    fi
done
exec make -f src/xbox/native/Makefile -j"$(nproc)" "$@"
