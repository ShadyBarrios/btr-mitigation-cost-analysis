# BTR Mitigation Cost Analysis

Periodic full branch-predictor invalidation in gem5. Every N predictor
lookups, the patch clears the BTB and indirect predictor.

## Setup

Use gem5 26.0.0.0. Copy build_opts_X86_BTR into gem5/build_opts/X86_BTR,
apply patches/btr-full-flush.patch inside the gem5 repo, then build:

    scons build/X86_BTR/gem5.opt -j"$(nproc)"

## Run

    cd test-suite
    GEM5=/path/to/gem5 ./run-test-suite.sh

This runs n1_compute, n2_memory, n3_textproc, t1_indirect_interp,
and t2_btb_footprint with flushing off and every 100000, 10000,
and 1000 predictor lookups.
