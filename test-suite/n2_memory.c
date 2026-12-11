/*
 * N2 - Memory-bound control program.
 *
 * Phase 1: pointer-chase through a randomly shuffled linked list whose
 *          footprint exceeds L2 (latency-bound, serialized misses).
 * Phase 2: STREAM-style copy / scale / add / triad over large arrays
 *          (bandwidth-bound, prefetch-friendly).
 *
 * Very few branches, all predictable. Tests whether the mitigation has any
 * side effects outside the branch predictor (e.g. on caches, TLB, or memory
 * ordering). Expected overhead: ~0%.
 *
 * Usage: n2_memory [scale]
 */
#include "common.h"

/* One node per 64-byte cache line. 128K nodes = 8 MiB footprint. */
#define LIST_NODES  (1 << 17)
#define CHASE_STEPS (1 << 20)

/* 3 arrays x 256K x 8 B = 6 MiB total. */
#define STREAM_N    (1 << 18)
#define STREAM_REPS 4

typedef struct node {
    struct node *next;
    uint64_t     val;
    uint8_t      pad[48];
} node_t;

static node_t   nodes[LIST_NODES];
static uint32_t perm[LIST_NODES];
static uint64_t sa[STREAM_N], sb[STREAM_N], sc[STREAM_N];

int main(int argc, char **argv)
{
    int scale = suite_scale(argc, argv);
    uint64_t seed = 0xC0FFEEULL;

    /* ---- setup (not measured): build one random cycle through all nodes ---- */
    for (uint32_t i = 0; i < LIST_NODES; i++)
        perm[i] = i;
    for (uint32_t i = LIST_NODES - 1; i > 0; i--) {   /* Fisher-Yates */
        uint32_t j = (uint32_t)(rng_next(&seed) % (i + 1));
        uint32_t t = perm[i]; perm[i] = perm[j]; perm[j] = t;
    }
    for (uint32_t i = 0; i < LIST_NODES; i++) {
        node_t *n = &nodes[perm[i]];
        n->next = &nodes[perm[(i + 1) % LIST_NODES]];
        n->val  = rng_next(&seed) & 0xffff;
    }
    for (int i = 0; i < STREAM_N; i++) {
        sa[i] = (uint64_t)i;
        sb[i] = (uint64_t)(i * 3 + 1);
        sc[i] = 0;
    }

    uint64_t chase_sum = 0, stream_sum = 0;
    const uint64_t k = 3;

    ROI_BEGIN();
    for (int it = 0; it < scale; it++) {
        /* Phase 1: dependent-load pointer chase. */
        node_t *p = &nodes[perm[it % LIST_NODES]];
        for (int s = 0; s < CHASE_STEPS; s++) {
            chase_sum += p->val;
            p = p->next;
        }

        /* Phase 2: STREAM kernels. */
        for (int r = 0; r < STREAM_REPS; r++) {
            for (int i = 0; i < STREAM_N; i++) sc[i] = sa[i];               /* copy  */
            for (int i = 0; i < STREAM_N; i++) sb[i] = k * sc[i];           /* scale */
            for (int i = 0; i < STREAM_N; i++) sc[i] = sa[i] + sb[i];       /* add   */
            for (int i = 0; i < STREAM_N; i++) sa[i] = sb[i] + k * sc[i];   /* triad */
        }
        stream_sum += sa[it % STREAM_N] + sc[STREAM_N - 1];
    }
    ROI_END();

    printf("n2_memory: scale=%d chase=%016llx stream=%016llx\n", scale,
           (unsigned long long)chase_sum, (unsigned long long)stream_sum);
    return 0;
}
