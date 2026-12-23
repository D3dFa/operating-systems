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
ln -s ../other 'input dir/link'
touch $'input dir/line\nbreak'
if "$exe" histd.conf histd.conf 2>/dev/null; then exit 1; fi
if "$exe" histd.conf log/hist.log 2>/dev/null; then exit 1; fi
printf 'keep this file\n' > unrelated.txt
if "$exe" histd.conf unrelated.txt 2>/dev/null; then exit 1; fi
grep -Fxq 'keep this file' unrelated.txt
"$exe" histd.conf "$pid_file" 9<histd.conf
first=$(cat "$pid_file")
wait_for grep -qsx 'nested/example.txt' log/hist.log
grep -qx 'nested/' log/hist.log
grep -qx '\.hidden' log/hist.log
grep -Eq '^\[[0-9]{4}-[0-9]{2}-[0-9]{2} ' log/hist.log
[[ "$(readlink "/proc/$first/cwd")" == / ]]
[[ ! -e "/proc/$first/fd/9" ]]
for fd in 0 1 2; do
    [[ "$(readlink "/proc/$first/fd/$fd")" == /dev/null ]]
done
grep -Fxq 'link' log/hist.log
if grep -Fq 'link/unique.txt' log/hist.log; then exit 1; fi
grep -Fxq 'line\nbreak' log/hist.log
touch 'input dir/new.txt'
wait_for grep -qsx 'new.txt' log/hist.log

printf 'source=missing\n' > histd.conf
kill -HUP "$first"
touch 'input dir/reload-failed.txt'
wait_for grep -qsx 'reload-failed.txt' log/hist.log

# An unusable log must not replace the last valid configuration.
ln -s "$area/unrelated.txt" log2/hist.log
printf 'source=other\ndestination=log2\ninterval=1\n' > histd.conf
kill -HUP "$first"
touch 'input dir/log-unusable.txt'
wait_for grep -qsx 'log-unusable.txt' log/hist.log
[[ "$(cat unrelated.txt)" == 'keep this file' ]]
unlink log2/hist.log

printf 'source=other\ndestination=log2\ninterval=30\n' > histd.conf
kill -HUP "$first"
wait_for grep -qsx 'unique.txt' log2/hist.log

"$exe" histd.conf "$pid_file"
second=$(cat "$pid_file")
[[ "$first" != "$second" ]]
[[ -d "/proc/$second" ]]
wait_for bash -c '[[ -z $(cat "/proc/$1/cmdline" 2>/dev/null | tr -d "\0") ]]' _ "$first"

# Rebuilding the executable must not prevent replacing the running instance.
bash "$(dirname "$exe")/build.sh"
[[ ! "$exe" -ef "/proc/$second/exe" ]]
touch other/after-rebuild.txt
"$exe" histd.conf "$pid_file"
third=$(cat "$pid_file")
[[ "$third" != "$second" ]]
[[ "$exe" -ef "/proc/$third/exe" ]]
wait_for test ! -e "/proc/$second/exe"
grep -Fxq 'after-rebuild.txt' log2/hist.log
kill -TERM "$third"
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
"$exe" histd.conf "$pid_file" 0<&- 1>&- 2>&-
kill -TERM "$(cat "$pid_file")"
wait_for test ! -s "$pid_file"
printf 'lab1 OK\n'
