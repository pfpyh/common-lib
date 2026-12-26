#!/bin/sh
# Runs ctest and retries only quarantined flaky tests (COMMO-71).
#
# usage: ctest-flaky-retry.sh <build-dir> [ctest args...]
#
# - Runs "ctest --test-dir <build-dir> [ctest args...]".
# - If it fails and every failed test is listed as "active" in
#   .github/flaky-tests.txt, only those tests are re-run (max RETRIES times).
# - If any non-quarantined test failed, the script fails without retrying.
set -u

RETRIES=2
SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
LIST="$SCRIPT_DIR/../flaky-tests.txt"

if [ "$#" -lt 1 ]; then
    echo "usage: $0 <build-dir> [ctest args...]" >&2
    exit 2
fi
BUILD_DIR=$1
shift

if ctest --test-dir "$BUILD_DIR" "$@"; then
    exit 0
fi

FAILED_LOG="$BUILD_DIR/Testing/Temporary/LastTestsFailed.log"
if [ ! -s "$FAILED_LOG" ]; then
    echo "::error::ctest failed without a failed-test list; not retrying"
    exit 1
fi

ACTIVE=$(awk -F'|' '
    /^[[:space:]]*#/ { next }
    NF < 2 { next }
    {
        name = $1; status = $2
        gsub(/^[ \t]+|[ \t]+$/, "", name)
        gsub(/^[ \t]+|[ \t]+$/, "", status)
        if (status == "active") print name
    }' "$LIST")

attempt=1
while [ "$attempt" -le "$RETRIES" ]; do
    FAILED=$(sed 's/^[0-9]*://' "$FAILED_LOG")
    for t in $FAILED; do
        if ! printf '%s\n' "$ACTIVE" | grep -Fxq -- "$t"; then
            echo "::error::non-quarantined test failed: $t"
            exit 1
        fi
    done

    REGEX=$(printf '%s\n' "$FAILED" | sed 's/[][\\.^$*+?(){}|]/\\&/g' | paste -sd'|' -)
    echo "::warning::retrying quarantined flaky tests (attempt $attempt/$RETRIES): $(printf '%s' "$FAILED" | tr '\n' ' ')"
    if ctest --test-dir "$BUILD_DIR" "$@" -R "^($REGEX)\$"; then
        exit 0
    fi
    attempt=$((attempt + 1))
done

echo "::error::quarantined flaky tests still failing after $RETRIES retries"
exit 1
