/*
 * T2 - Targeted: large direct-branch BTB footprint (BTB re-warm).
 *
 * 1024 distinct non-inlined functions are called from 1024 distinct direct
 * call sites in a straight-line loop body. There are no indirect branches and
 * no data-dependent conditionals, so every branch here is trivially
 * predictable *once its target is in the BTB*. After warm-up the baseline
 * should see ~0 BTB misses.
 *
 * The BTR full-flush patch calls btb->memInvalidate() every N branch-predictor
 * lookups. Each flush makes every one of the ~2K branch PCs here (calls +
 * returns) miss the BTB again, so each taken branch has to be redirected
 * later (at decode). Per-flush cost scales with min(N, footprint). With
 * N <= ~2K the BTB never warms up. The test isolates the BTB half of the
 * mitigation and shows its cost on ordinary large-code-footprint programs
 * (no indirect branches involved).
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

#define ITERS 4000

/* Each function gets a distinct constant (its hex id) so the compiler cannot
 * fold identical bodies together (-fipa-icf) and every call site keeps its own
 * target. */
#define FN(id)                                                              \
    __attribute__((noinline, noclone)) static uint64_t f_##id(uint64_t x)   \
    { return (x ^ 0x##id##ULL) * 0x9E3779B97F4A7C15ULL + 0x##id##ULL; }

#define CALL(id) x = f_##id(x);

/* 4 x 16 x 16 = 1024 expansions with ids 000..3ff. */
#define L1(M, p) M(p##0) M(p##1) M(p##2) M(p##3) M(p##4) M(p##5) M(p##6)    \
                 M(p##7) M(p##8) M(p##9) M(p##a) M(p##b) M(p##c) M(p##d)    \
                 M(p##e) M(p##f)
#define L2(M, p) L1(M, p##0) L1(M, p##1) L1(M, p##2) L1(M, p##3)            \
                 L1(M, p##4) L1(M, p##5) L1(M, p##6) L1(M, p##7)            \
                 L1(M, p##8) L1(M, p##9) L1(M, p##a) L1(M, p##b)            \
                 L1(M, p##c) L1(M, p##d) L1(M, p##e) L1(M, p##f)
#define L3(M)    L2(M, 0) L2(M, 1) L2(M, 2) L2(M, 3)

L3(FN)

#define NUM_FUNCS 1024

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
        L3(CALL)
        checksum += x;
    }
    ROI_END();

    printf("t2_btb_footprint: scale=%d funcs=%d calls=%lld checksum=%016llx\n",
           scale, NUM_FUNCS, (long long)iters * NUM_FUNCS,
           (unsigned long long)checksum);
    return 0;
}
