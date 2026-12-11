/*
 * T2 - Targeted: direct-branch BTB working set (BTB re-warm).
 *
 * 64 distinct non-inlined functions are called from 64 distinct direct call
 * sites in a straight-line loop body. There are no indirect branches and no
 * data-dependent conditionals, so every branch here is trivially predictable
 * *once its target is in the BTB*.
 *
 * Sizing: gem5's default BTB (SimpleBTB) has 4096 entries, is direct-mapped,
 * and on x86 uses instShiftAmt=0, so it is indexed by the low 12 bits of the
 * PC and only covers a 4 KB window of code before branches alias. The hot code
 * here (~3 KB: 64 x 32 B functions + call sites) fits inside that window, so
 * the unmitigated baseline hits in the BTB on essentially every call after
 * warm-up. (A larger footprint thrashes the BTB even without the mitigation
 * and hides its cost.)
 *
 * The BTR full-flush patch calls btb->memInvalidate() every N branch-predictor
 * lookups. Each flush makes every call site miss the BTB once more, so each
 * taken call is redirected late (at decode). One loop iteration is ~130
 * predictor lookups, so with N = 1000 the BTB is re-warmed every ~8
 * iterations. The test isolates the BTB half of the mitigation and shows its
 * cost on ordinary code (no indirect branches involved).
 *
 * Stats to compare (baseline vs. BTR_FLUSH_EVERY=N):
 *   system.cpu.branchPred.btrFullFlushes
 *   system.cpu.branchPred.BTBLookups / BTBHits (BTB hit ratio)
 *   system.cpu.bac.squashBranchDecode
 *   system.cpu.branchPred.corrected_0::CallDirect
 *   system.cpu.numCycles, system.cpu.ipc
 *
 * Usage: t2_btb_footprint [scale]
 */
#include "common.h"

#define ITERS 64000

/* Each function gets a distinct constant (its hex id) so the compiler cannot
 * fold identical bodies together (-fipa-icf) and every call site keeps its own
 * target. */
#define FN(id)                                                              \
    __attribute__((noinline, noclone)) static uint64_t f_##id(uint64_t x)   \
    { return (x ^ 0x##id##ULL) * 0x9E3779B97F4A7C15ULL + 0x##id##ULL; }

#define CALL(id) x = f_##id(x);

/* 4 x 16 = 64 expansions with ids 00..3f. */
#define L1(M, p) M(p##0) M(p##1) M(p##2) M(p##3) M(p##4) M(p##5) M(p##6)    \
                 M(p##7) M(p##8) M(p##9) M(p##a) M(p##b) M(p##c) M(p##d)    \
                 M(p##e) M(p##f)
#define L2(M)    L1(M, 0) L1(M, 1) L1(M, 2) L1(M, 3)

L2(FN)

#define NUM_FUNCS 64

int main(int argc, char **argv)
{
    int scale = suite_scale(argc, argv);
    long iters = (long)ITERS * scale;

    /* ---- setup (not measured) ---- */
    uint64_t seed = 0xB7B7B7ULL;
    uint64_t x = rng_next(&seed);
    uint64_t checksum = 0;

    ROI_BEGIN();
    for (long it = 0; it < iters; it++) {
        L2(CALL)
        checksum += x;
    }
    ROI_END();

    printf("t2_btb_footprint: scale=%d funcs=%d calls=%lld checksum=%016llx\n",
           scale, NUM_FUNCS, (long long)iters * NUM_FUNCS,
           (unsigned long long)checksum);
    return 0;
}
