# Mitigation-cost test suite

Programs for measuring the cost of the BTR full-flush mitigation
(`patches/btr-full-flush.patch` on `falak-full-flush`). Every N
branch-predictor lookups, the patch flushes the BTB (`btb->memInvalidate()`)
and the indirect predictor (`iPred->reset()`) and counts each flush in
`system.cpu.branchPred.btrFullFlushes`.

There are two groups:

- **Normal (`n*`)**: everyday programs (compute, memory, text processing). They
  show whether the mitigation slows down ordinary code. Each file's header
  describes what it does.
- **Targeted (`t*`)**: programs built to stress the two structures the patch
  flushes. Each one depends on predictor state that is fully learnable, so
  losing that state on every flush shows up clearly in the stats.

## Files

| File | Purpose |
|---|---|
| `n*.c`, `t*.c` | Test programs |
| `common.h` | Shared helpers: ROI markers, deterministic PRNG, `scale` argument |
| `Makefile` | Builds native or gem5 binaries (and gem5's `libm5`) |
| `gem5-config.py` | gem5 SE-mode config: X86 O3 CPU, 32 kB L1I/L1D, DDR3, 1 GHz |
| `run-test-suite.sh` | Runs programs in gem5 across flush settings and prints a summary |

## Requirements

- gcc that can link static binaries (`-static`).
- A gem5 source tree, `~/gem5` by default (override with `GEM5=/path`).
  `scons` is needed to build `libm5`.
- **To measure the mitigation**, gem5 must be built with the patch applied
  (see `RUNNING.md` on `falak-full-flush`):
  ```
  cd ~/gem5 && git apply /path/to/patches/btr-full-flush.patch
  scons build/X86_BTR/gem5.opt -j"$(nproc)"   # or build/ALL/gem5.opt
  ```
  An unpatched gem5 can still run the baseline (no flush). If a flush is
  requested on an unpatched build, `gem5-config.py` exits with an error
  instead of silently running without the mitigation.

## Building

```
make              # native static binaries -> build/native/ (ROI markers are no-ops)
make M5=1         # gem5 binaries with ROI markers -> build/m5/
make targeted     # build only the t* programs (add M5=1 for gem5)
make run-native   # build and run everything natively as a correctness check
make m5lib        # build only gem5's libm5.a
```

- **Native builds** are a fast correctness check. Each program verifies its
  own result or prints a checksum, and the process finishes in under a
  second. Native timing says nothing about the mitigation.
- **`M5=1` builds** link gem5's `libm5.a`, and `make` builds that library
  (`$GEM5/util/m5/build/x86/out/libm5.a`) the first time it's needed.
  `ROI_BEGIN`/`ROI_END` reset and dump gem5 stats, so setup work isn't
  measured.

Every program takes an optional `scale` argument (default 1) that lengthens
the run.

## Running in gem5

### Full sweep: `run-test-suite.sh`

```
./run-test-suite.sh                              # all programs, all flush settings
./run-test-suite.sh t1_indirect_interp t2_btb_footprint
FLUSH="0 1000" JOBS=4 ./run-test-suite.sh        # fewer settings, 4 runs in parallel
```

The script builds the `M5=1` binaries, runs each program once per flush
interval, and prints a summary table taken from the ROI stats block: cycles,
IPC, flush count, indirect mispredictions, and decode squashes. A column shows
`-` when the stat doesn't exist, for example `flushes` on an unpatched gem5.

| Variable | Default | Meaning |
|---|---|---|
| `GEM5` | `~/gem5` | gem5 source tree |
| `GEM5_BIN` | `$GEM5/build/X86_BTR/gem5.opt` if present, else `$GEM5/build/ALL/gem5.opt` | gem5 binary |
| `FLUSH` | `0 100000 10000 1000` | Flush intervals in predictor lookups; `0` = mitigation off |
| `SCALE` | `1` | `scale` argument passed to every program |
| `JOBS` | `1` | Number of gem5 runs in parallel |
| `OUT` | `m5runs` | Output directory (gitignored) |

Each run writes to `$OUT/<program>/<off|flushN>/`:
- `stats.txt`: the **second** stats block covers only the measured region
- `simout.txt`: the program's output. Its checksum should match the native run.
- `simerr.txt`: gem5 warnings and errors

### Single run

```
BTR_FLUSH_ENABLED=1 BTR_FLUSH_EVERY=1000 \
    ~/gem5/build/X86_BTR/gem5.opt -d m5out gem5-config.py build/m5/t2_btb_footprint 1
```

`gem5-config.py` takes the binary followed by its arguments. It reads the same
`BTR_FLUSH_ENABLED` / `BTR_FLUSH_EVERY` environment variables as
`gem5-configs/example/o3-config.py` on `falak-full-flush`. It also uses the
same system, so the results can be compared with `results/*.stats.txt`.

## Targeted programs

### T1: `t1_indirect_interp`, learnable indirect dispatch

**Target:** the indirect-predictor reset (`iPred->reset()`).

**What it does:** a small register-based bytecode interpreter. Each bytecode
instruction (load, add, multiply-add, xor, rotate, decrement, jump-if-not-zero,
halt) has its own non-inlined handler function. The main loop dispatches every
instruction from a single call site through a function-pointer table:

```c
pc = dispatch[in->op](&vm, in, pc);
```

This compiles to one indirect call (`call *(%r14,%rax,8)`). The interpreted
program is a fixed nested loop (64 inner iterations × 8192·scale outer
iterations, about 3.2M dispatches at scale 1). After the interpreter finishes,
the result is checked against the same computation written in plain C.

**Why it targets the mitigation:** all dispatches go through one call site, so
the target depends on which instructions ran just before it. The loop body
repeats with a short period, and a predictor that uses recent branch history
can learn it completely. On the unpatched baseline, indirect mispredictions
should be close to zero. Each flush erases what the predictor learned, and it
has to re-learn the sequence. This is the opposite of `indirect_workload.c`,
which jumps to random targets: the predictor can't learn those anyway, so the
flush costs it little on that front. T1 represents interpreters, virtual
method calls and switch-based state machines, where the indirect predictor
normally does well.

**What to compare (baseline vs. flush):**
- `system.cpu.branchPred.btrFullFlushes`
- `system.cpu.branchPred.indirectMispredicted`, `indirectMisses`
- `system.cpu.branchPred.corrected_0::CallIndirect`
- `system.cpu.numCycles`, `system.cpu.ipc`

**Measured baseline (unpatched gem5, no flush, scale 1):** 56.7M
instructions, 17.9M cycles, IPC 3.16, **0 indirect mispredictions**, 104 decode
squashes. The predictor learns the dispatch sequence completely, so the flush
has real state to destroy.

**Expected:** indirect mispredictions rise roughly with the number of flushes
times the number of dispatch contexts that must be re-learned after each one.
Overhead should grow as `BTR_FLUSH_EVERY` shrinks.

### T2: `t2_btb_footprint`, direct-branch BTB working set

**Target:** the BTB invalidation (`btb->memInvalidate()`).

**What it does:** 64 distinct, non-inlined functions (`f_00` … `f_3f`) are
generated with preprocessor macros. Each function is two 1-cycle ALU ops
(`(x ^ 0x1id) + 0xid`) with its own constants, which stops the compiler from
merging identical functions. The main loop calls all 64 in a straight line
from 64 separate direct call sites, 64000·scale times (about 4.1M calls at
scale 1). Every call takes the loop counter as its argument and adds its result
into one of 4 independent accumulators, so no call waits on another call's
result. The disassembly confirms all 64 call sites survive compilation.

**Why it's front-end bound:** the first version chained `x = f(x)` through a
64-bit multiply. That made a ~5-cycle serial dependency per call (IPC 1.01,
32.6M cycles). The flush did cause many more BTB misses, but each late
redirect at decode overlapped with that chain, so total cycles barely changed.
The current version has no meaningful back-end dependency, so the core is
limited by how fast fetch can follow the call/return stream (~2.2 cycles per
call). Every redirect the flush causes is now lost fetch bandwidth and shows
up directly in `numCycles`.

**Why it targets the mitigation:** the program has no indirect branches and no
data-dependent conditionals. Every branch is easy to predict, as long as its
target is in the BTB. After warm-up, the baseline almost never misses. Each
flush empties the BTB, so every call site misses once more and its taken
branch gets redirected late, at decode. One loop iteration is about 130
predictor lookups, so with `BTR_FLUSH_EVERY=1000` the BTB is rebuilt every ~8
iterations. T2 isolates the BTB half of the mitigation on ordinary code. The
existing results suggest this half drives most of the overhead:
`squashBranchDecode` rises from 365 (off) to 47,825 (flush every 1k) for
`indirect_workload`.

**Why only 64 functions:** gem5's default BTB (`SimpleBTB`) has 4096 entries,
is direct-mapped, and on x86 uses `instShiftAmt=0`. It is indexed by the low
12 bits of the PC, so it covers only a **4 KB window of code** before branches
start evicting each other. T2's hot code is about 3 KB, so it fits. A first
version with 1024 functions (~41 KB of code) thrashed the BTB even with no
flush: one decode redirect per call (4.1M) and an IPC of 0.24. In that state
the flush has nothing left to destroy, so its cost would be invisible. Any
larger version of this test must keep its hot code under 4 KB, or the config
must use a bigger or set-associative BTB.

**Measured baseline (unpatched gem5, no flush, scale 1):** 25.0M instructions,
9.10M cycles, IPC 2.74, 167 decode squashes, 182 mispredicts. BTB hits are
about 50% of BTB lookups (4.16M / 8.26M) because returns are predicted by the
RAS, not the BTB, so use `squashBranchDecode` rather than the BTB hit ratio as
the main signal.

**What to compare (baseline vs. flush):**
- `system.cpu.branchPred.btrFullFlushes`
- `system.cpu.bac.squashBranchDecode` (primary signal)
- `system.cpu.branchPred.corrected_0::CallDirect`
- BTB lookups vs. hits
- `system.cpu.numCycles`, `system.cpu.ipc`

**Expected:** decode squashes go from ~0 on the baseline to roughly
(number of flushes × 64). Cycles rise to match as the flush interval shrinks.
