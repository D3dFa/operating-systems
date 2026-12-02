#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

build_path=$(mktemp -d)
trap 'rm -rf "$build_path"' EXIT
TMPDIR="$build_path" make
[[ -z "$(ls -A "$build_path")" ]]
export QT_QPA_PLATFORM=offscreen
export XDG_RUNTIME_DIR="$build_path/runtime"
install -d -m 700 "$XDG_RUNTIME_DIR"
for type in mmap shm pipe; do
    result=$(timeout 15s "./host_$type" --self-test)
    grep -Fxq 'lab2 OK, 5 rounds' <<< "$result"
    printf 'lab2 %s OK\n' "$type"
done
