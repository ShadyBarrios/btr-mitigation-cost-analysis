#!/usr/bin/env bash
# Run the test suite in gem5 across BTR flush settings and summarize the
# measured region (ROI) of each run.
#
# Usage: ./run-test-suite.sh [program...]        (default: all programs)
#
# Environment:
#   GEM5        gem5 source tree                   (default: ~/gem5)
#   GEM5_BIN    gem5 binary  (default: $GEM5/build/X86_BTR/gem5.opt if it
#               exists, else $GEM5/build/ALL/gem5.opt)
#   FLUSH       space-separated flush intervals; 0 = mitigation off
#               (default: "0 100000 10000 1000")
#   SCALE       scale argument passed to every program (default: 1)
#   JOBS        gem5 runs in parallel (default: 1)
#   OUT         output directory (default: m5runs)
#
# Each run writes to $OUT/<program>/<off|flushN>/ (stats.txt, simout.txt,
# simerr.txt). The summary uses the second stats block (ROI only).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
cd "$HERE"

GEM5="${GEM5:-$HOME/gem5}"
if [[ -z "${GEM5_BIN:-}" ]]; then
    if [[ -x "$GEM5/build/X86_BTR/gem5.opt" ]]; then
        GEM5_BIN="$GEM5/build/X86_BTR/gem5.opt"
    else
        GEM5_BIN="$GEM5/build/ALL/gem5.opt"
    fi
fi
FLUSH="${FLUSH:-0 100000 10000 1000}"
SCALE="${SCALE:-1}"
JOBS="${JOBS:-1}"
OUT="${OUT:-m5runs}"
CONFIG="$HERE/gem5-config.py"

if [[ $# -gt 0 ]]; then
    PROGS=("$@")
else
    PROGS=(n1_compute n2_memory n3_textproc t1_indirect_interp t2_btb_footprint)
fi

[[ -x "$GEM5_BIN" ]] || { echo "gem5 binary not found: $GEM5_BIN" >&2; exit 1; }

make --no-print-directory M5=1 GEM5="$GEM5"

cfg_name() { [[ "$1" == 0 ]] && echo off || echo "flush$1"; }

# One job per (program, interval).
run_one() {
    local prog="$1" every="$2"
    local dir="$OUT/$prog/$(cfg_name "$every")"
    local enabled=1
    [[ "$every" == 0 ]] && enabled=0
    mkdir -p "$dir"
    echo "[run] $prog $(cfg_name "$every")"
    if ! BTR_FLUSH_ENABLED=$enabled BTR_FLUSH_EVERY=$every \
        "$GEM5_BIN" -re -d "$dir" "$CONFIG" "build/m5/$prog" "$SCALE"; then
        echo "[FAIL] $prog $(cfg_name "$every") - see $dir/simerr.txt" >&2
        return 1
    fi
}
export -f run_one cfg_name
export GEM5_BIN CONFIG SCALE OUT

status=0
for prog in "${PROGS[@]}"; do
    for every in $FLUSH; do
        echo "$prog $every"
    done
done | xargs -P "$JOBS" -n 2 bash -c 'run_one "$0" "$1"' || status=1

# Print the value of a stat from the 2nd stats block (the ROI), "-" if absent.
roi_stat() {
    awk -v name="$2" '
        /Begin Simulation Statistics/ { block++ }
        block == 2 && $1 == name { print $2; found = 1; exit }
        END { if (!found) print "-" }' "$1"
}

echo
printf "%-20s %-12s %14s %10s %10s %12s %12s\n" \
    program config cycles ipc flushes indirMispred decodeSquash
for prog in "${PROGS[@]}"; do
    for every in $FLUSH; do
        s="$OUT/$prog/$(cfg_name "$every")/stats.txt"
        if [[ ! -f "$s" ]]; then
            printf "%-20s %-12s %14s\n" "$prog" "$(cfg_name "$every")" missing
            continue
        fi
        printf "%-20s %-12s %14s %10s %10s %12s %12s\n" \
            "$prog" "$(cfg_name "$every")" \
            "$(roi_stat "$s" system.cpu.numCycles)" \
            "$(roi_stat "$s" system.cpu.ipc)" \
            "$(roi_stat "$s" system.cpu.branchPred.btrFullFlushes)" \
            "$(roi_stat "$s" system.cpu.branchPred.indirectMispredicted)" \
            "$(roi_stat "$s" system.cpu.bac.squashBranchDecode)"
    done
done
exit $status
