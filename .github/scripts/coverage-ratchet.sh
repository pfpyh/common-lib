#!/bin/sh
# Coverage ratchet (COMMO-89).
# Fails when line or function coverage drops by MAX_DROP percentage points or
# more below the recorded baseline. Branch coverage is not gated.
#
# usage: coverage-ratchet.sh <baseline file> <lcov summary file>
set -u

BASELINE=$1
SUMMARY=$2
MAX_DROP=1.0

report() {
    echo "$1"
    if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
        echo "$1" >> "$GITHUB_STEP_SUMMARY"
    fi
}

# No baseline, nothing to compare against: record and pass.
if [ ! -s "$BASELINE" ]; then
    echo "::warning::coverage baseline not found ($BASELINE), ratchet skipped"
    report "Coverage ratchet: no baseline, skipped."
    [ -f "$SUMMARY" ] && cat "$SUMMARY"
    exit 0
fi

# A missing measurement is an error: passing here would hide a regression.
if [ ! -s "$SUMMARY" ]; then
    echo "::error::coverage summary not found ($SUMMARY)"
    exit 1
fi

status=0
report "### Coverage ratchet (fails on a drop of ${MAX_DROP}%p or more)"
for metric in lines functions; do
    base=$(awk -v m="$metric" '$1 == m { print $2, $3; exit }' "$BASELINE")
    current=$(sed -n "s/^ *${metric}\.*: .*(\([0-9][0-9]*\) of \([0-9][0-9]*\) ${metric}).*/\1 \2/p" "$SUMMARY")

    result=$(echo "$base $current" | awk -v m="$metric" -v max="$MAX_DROP" '
        NF != 4 || $2 <= 0 || $4 <= 0 { exit 2 }
        {
            b = 100 * $1 / $2
            c = 100 * $3 / $4
            fail = (b - c >= max - 1e-9)
            printf "- %s: %.2f%% (%d/%d), baseline %.2f%% (%d/%d), change %+.2f%%p: %s\n", \
                   m, c, $3, $4, b, $1, $2, c - b, fail ? "FAIL" : "ok"
            exit fail
        }')
    rc=$?

    case $rc in
        0) report "$result" ;;
        1) report "$result"
           echo "::error::$metric coverage dropped by ${MAX_DROP}%p or more below the baseline"
           status=1 ;;
        *) echo "::error::cannot read $metric coverage (baseline: '$base', current: '$current')"
           status=1 ;;
    esac
done

branches=$(grep -E '^ *branches\.*:' "$SUMMARY" | sed 's/^ *branches\.*: *//')
report "- branches (trend only, not gated): ${branches:-not reported}"

exit $status
