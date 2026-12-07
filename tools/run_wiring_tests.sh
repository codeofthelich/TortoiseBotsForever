#!/usr/bin/env bash
# Runs every wiring test (forever/tools/test_*wiring*.py and tools/test_*wiring*.py), in parallel, and fails if any fails.
# CI calls this so a wiring test that no longer matches the code cannot go unnoticed.
#
# A file that uses unittest is run with `python3 -m unittest <file>`, so its tests run whether or not it has a main block,
# and it FAILS when it ran 0 tests (a unittest file that runs nothing proves nothing). A plain script is run as a script.
#   tools/run_wiring_tests.sh                 run them all
#   tools/run_wiring_tests.sh --one <file>    run one file (used by the parallel runner)
set -u
cd "$(dirname "$0")/.."

if [ "${1:-}" = "--one" ]; then
    t="$2"
    if grep -q "unittest" "$t"; then
        out=$(python3 -m unittest "$t" 2>&1)
        rc=$?
        ran=$(printf '%s\n' "$out" | sed -n 's/^Ran \([0-9]*\) test.*/\1/p' | tail -1)
        if [ "$rc" -eq 0 ] && { [ -z "$ran" ] || [ "$ran" -eq 0 ]; }; then
            echo "FAILED: $t ran 0 tests"
            exit 1
        fi
    else
        out=$(python3 "$t" 2>&1)
        rc=$?
    fi
    if [ "$rc" -ne 0 ]; then
        echo "FAILED: $t"
        printf '%s\n' "$out" | tail -25
        exit 1
    fi
    exit 0
fi

shopt -s nullglob
files=(forever/tools/test_*wiring*.py tools/test_*wiring*.py)
count=${#files[@]}
[ "$count" -gt 0 ] || { echo "wiring tests: none found"; exit 1; }
jobs=$(nproc 2>/dev/null || echo 2)
if printf '%s\0' "${files[@]}" | xargs -0 -n1 -P "$jobs" bash "$0" --one; then
    echo "wiring tests: $count run, 0 failed"
else
    echo "wiring tests: $count run, some FAILED"
    exit 1
fi
