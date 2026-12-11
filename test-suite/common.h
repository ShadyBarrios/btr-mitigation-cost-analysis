/*
 * Shared helpers for the mitigation-cost test suite.
 *
 * ROI_BEGIN / ROI_END mark the measured region. When built with -DUSE_M5
 * (make M5=1) they reset and dump gem5 stats, so setup work is excluded from
 * the second stats block in m5out/stats.txt. Without USE_M5 they are no-ops and the
 * programs run natively for quick correctness checks.
 */
#ifndef SUITE_COMMON_H
#define SUITE_COMMON_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef USE_M5
#include <gem5/m5ops.h>
#define ROI_BEGIN() m5_reset_stats(0, 0)
#define ROI_END()   m5_dump_stats(0, 0)
#else
#define ROI_BEGIN() ((void)0)
#define ROI_END()   ((void)0)
#endif

/* Deterministic PRNG (xorshift64*) so baseline and patched runs execute
 * exactly the same instruction stream. */
static inline uint64_t rng_next(uint64_t *s)
{
    uint64_t x = *s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *s = x;
    return x * 0x2545F4914F6CDD1DULL;
}

/* Optional scale factor from argv[1] (default 1) to lengthen/shorten runs. */
static inline int suite_scale(int argc, char **argv)
{
    int s = (argc > 1) ? atoi(argv[1]) : 1;
    return s > 0 ? s : 1;
}

#endif
