#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
bash build.sh
exe="$PWD/histd"
area=$(mktemp -d)
pid_file="$area/histd.pid"
trap 'if [[ -s "$pid_file" ]]; then kill -TERM "$(cat "$pid_file")" 2>/dev/null || true; fi; rm -rf "$area"' EXIT

wait_for() {
    for ((attempt=0; attempt<100; attempt++)); do
        if "$@"; then return 0; fi
        sleep 0.05
    done
    printf 'Timed out: %s\n' "$*" >&2
    return 1
}

mkdir -p "$area/input dir/nested" "$area/other" "$area/log" "$area/log2"
touch "$area/input dir/nested/example.txt" "$area/input dir/.hidden" "$area/other/unique.txt"
cat > "$area/histd.conf" <<'EOF'
source=input dir
destination=log
interval=1
EOF

cd "$area"
"$exe" histd.conf "$pid_file"
first=$(cat "$pid_file")
wait_for grep -qsx 'nested/example.txt' log/hist.log
grep -qx 'nested/' log/hist.log
grep -qx '\.hidden' log/hist.log
grep -Eq '^\[[0-9]{4}-[0-9]{2}-[0-9]{2} ' log/hist.log
[[ "$(readlink "/proc/$first/cwd")" == / ]]
touch 'input dir/new.txt'
wait_for grep -qsx 'new.txt' log/hist.log

printf 'source=missing\n' > histd.conf
kill -HUP "$first"
touch 'input dir/reload-failed.txt'
wait_for grep -qsx 'reload-failed.txt' log/hist.log

printf 'source=other\ndestination=log2\ninterval=30\n' > histd.conf
kill -HUP "$first"
wait_for grep -qsx 'unique.txt' log2/hist.log

"$exe" histd.conf "$pid_file"
second=$(cat "$pid_file")
[[ "$first" != "$second" ]]
[[ -d "/proc/$second" ]]
wait_for bash -c '[[ -z $(cat "/proc/$1/cmdline" 2>/dev/null | tr -d "\0") ]]' _ "$first"
kill -TERM "$second"
wait_for test ! -s "$pid_file"

# A stale PID file must never send a signal to an unrelated process.
sleep 30 &
unrelated=$!
printf '%s\n' "$unrelated" > "$pid_file"
"$exe" histd.conf "$pid_file"
kill -0 "$unrelated"
kill "$unrelated"
wait "$unrelated" || true
kill -TERM "$(cat "$pid_file")"
wait_for test ! -s "$pid_file"
printf 'lab1 OK\n'
