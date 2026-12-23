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

# The three independent games can wait for the real Qt timers concurrently.
pids=()
for type in mmap shm pipe; do
    timeout -k 2s 18s "./host_$type" --self-test > "$build_path/$type.log" &
    pids+=("$!")
done
for pid in "${pids[@]}"; do wait "$pid"; done
for type in mmap shm pipe; do
    grep -Fxq 'lab2 OK, 5 rounds' "$build_path/$type.log"
    printf 'lab2 %s OK\n' "$type"
done

timeout -k 2s 18s bash tests/stalled-client.sh "$build_path/client.log"
printf 'lab2 timeout OK\n'
