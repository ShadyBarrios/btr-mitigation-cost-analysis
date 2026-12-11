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
 * The program is deliberately front-end bound. Each function is two 1-cycle
 * ALU ops on the loop counter, and the call sites do not feed each other:
 * every call takes the loop counter `it` as its argument and adds its result
 * into one of 4 independent accumulators. So nothing in the back end hides the
 * fetch redirects. (An earlier version chained x = f(x) through a 64-bit
 * multiply. That gave a ~5-cycle serial chain per call and IPC ~1, and the
 * decode redirects caused by the flush overlapped with that chain, so total
 * cycles barely moved even though BTB misses went way up.)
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
 * target. The body is two 1-cycle ALU ops (no multiply) so it adds almost no
 * back-end latency. */
#define FN(id)                                                              \
    __attribute__((noinline, noclone)) static uint64_t f_##id(uint64_t x)   \
    { return (x ^ 0x1##id##ULL) + 0x##id##ULL; }

/* Every call reads only the loop counter, never another call's result, and
 * the results go round-robin into 4 accumulators (the low 2 bits of the id).
 * Each accumulator gets one 1-cycle add every 4 calls, so the only serial
 * dependency is far shorter than the fetch time of the call/return stream. */
#define CALL(id) acc[0x##id & 3] += f_##id((uint64_t)it);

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
    uint64_t acc[4];
    for (int i = 0; i < 4; i++)
        acc[i] = rng_next(&seed);

    ROI_BEGIN();
    for (long it = 0; it < iters; it++) {
        L2(CALL)
    }
    ROI_END();

    uint64_t checksum = acc[0] ^ (acc[1] << 1) ^ (acc[2] << 2) ^ (acc[3] << 3);

    printf("t2_btb_footprint: scale=%d funcs=%d calls=%lld checksum=%016llx\n",
           scale, NUM_FUNCS, (long long)iters * NUM_FUNCS,
           (unsigned long long)checksum);
    return 0;
}
