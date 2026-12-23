#!/usr/bin/env bash
set -euo pipefail

# Pause a real child. SIGTERM alone would leave it stopped and hang waitpid.
LC_ALL=C ./host_pipe --self-test >"$1" 2>&1 &
host=$!
child=
for ((i=0; i<200; ++i)); do
    read -r child < "/proc/$host/task/$host/children" || true
    if [[ -n "$child" ]]; then break; fi
    sleep 0.01
done
[[ "$child" =~ ^[0-9]+$ ]]
kill -STOP "$child"
status=0
wait "$host" || status=$?
[[ $status == 1 && ! -d "/proc/$child" ]]
grep -Fq 'sem_timedwait: Connection timed out' "$1"
