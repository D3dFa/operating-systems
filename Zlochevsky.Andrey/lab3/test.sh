#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
bash build.sh

check() {
    local worker_limit=$1 elements=$2
    local output
    output=$(timeout 30s ./parallel_sets --elements "$elements" --threads "$worker_limit" --repeats 2)
    grep -Fxq 'lab3 OK' <<< "$output"
    grep -Eq '^fixed[[:space:]]+writers[[:space:]]+OK' <<< "$output"
    grep -Eq '^random[[:space:]]+readers[[:space:]]+OK' <<< "$output"
    local mixed=$((worker_limit * (worker_limit - 1)))
    [[ "$(grep -cE '^(fixed|random)[[:space:]]+mixed[[:space:]]+OK' <<< "$output")" -eq "$mixed" ]]
}

check 2 1
check 4 120

output=$(timeout 30s ./parallel_sets --elements 80 --threads 4 --writers 1 --readers 2 --repeats 2)
[[ "$(grep -cE '^(fixed|random)[[:space:]]+mixed[[:space:]]+OK' <<< "$output")" -eq 4 ]]
if ./parallel_sets --threads -1 >/dev/null 2>&1; then
    echo 'negative thread count should be rejected' >&2
    exit 1
fi
printf 'lab3 tests OK\n'
