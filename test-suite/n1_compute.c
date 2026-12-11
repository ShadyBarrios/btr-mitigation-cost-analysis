/*
 * N1 - Compute-bound control program.
 *
 * Integer matrix multiply + iterative quicksort. Tight loops with highly
 * predictable direct branches and almost no indirect branches. Expected
 * overhead from a BTB-oriented mitigation: ~0%. A non-zero result here
 * indicates a global cost of the patch.
 *
 * Usage: n1_compute [scale]
 */
#include "common.h"
#include <string.h>

#define MAT_N    96
#define SORT_N   (1 << 17)   /* 131072 elements */

static int32_t A[MAT_N][MAT_N], B[MAT_N][MAT_N], C[MAT_N][MAT_N];
static int32_t arr[SORT_N];
static int32_t arr_src[SORT_N];

static void matmul(void)
{
    for (int i = 0; i < MAT_N; i++)
        for (int j = 0; j < MAT_N; j++) {
            int32_t sum = 0;
            for (int k = 0; k < MAT_N; k++)
                sum += A[i][k] * B[k][j];
            C[i][j] = sum;
        }
}

static void insertion_sort(int32_t *a, int lo, int hi)
{
    for (int i = lo + 1; i <= hi; i++) {
        int32_t v = a[i];
        int j = i - 1;
        while (j >= lo && a[j] > v) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = v;
    }
}

/* Iterative quicksort with an explicit stack (no recursion -> no return-stack
 * noise), median-of-three pivot, insertion sort for small partitions. */
static void quicksort(int32_t *a, int n)
{
    int stack[128];
    int sp = 0;
    stack[sp++] = 0;
    stack[sp++] = n - 1;

    while (sp > 0) {
        int hi = stack[--sp];
        int lo = stack[--sp];
        if (hi - lo < 16) {
            insertion_sort(a, lo, hi);
            continue;
        }
        int mid = lo + (hi - lo) / 2;
        if (a[mid] < a[lo]) { int32_t t = a[mid]; a[mid] = a[lo]; a[lo] = t; }
        if (a[hi]  < a[lo]) { int32_t t = a[hi];  a[hi]  = a[lo]; a[lo] = t; }
        if (a[hi]  < a[mid]) { int32_t t = a[hi]; a[hi] = a[mid]; a[mid] = t; }
        int32_t pivot = a[mid];

        int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < pivot) i++;
            while (a[j] > pivot) j--;
            if (i <= j) {
                int32_t t = a[i]; a[i] = a[j]; a[j] = t;
                i++; j--;
            }
        }
        /* Push larger partition first so the stack stays O(log n). */
        if (j - lo > hi - i) {
            if (lo < j) { stack[sp++] = lo; stack[sp++] = j; }
            if (i < hi) { stack[sp++] = i;  stack[sp++] = hi; }
        } else {
            if (i < hi) { stack[sp++] = i;  stack[sp++] = hi; }
            if (lo < j) { stack[sp++] = lo; stack[sp++] = j; }
        }
    }
}

int main(int argc, char **argv)
{
    int scale = suite_scale(argc, argv);
    uint64_t seed = 0x1234567ULL;

    /* ---- setup (not measured) ---- */
    for (int i = 0; i < MAT_N; i++)
        for (int j = 0; j < MAT_N; j++) {
            A[i][j] = (int32_t)(rng_next(&seed) & 0xff) - 128;
            B[i][j] = (int32_t)(rng_next(&seed) & 0xff) - 128;
        }
    for (int i = 0; i < SORT_N; i++)
        arr_src[i] = (int32_t)rng_next(&seed);

    uint64_t checksum = 0;

    ROI_BEGIN();
    for (int it = 0; it < scale; it++) {
        matmul();
        for (int i = 0; i < MAT_N; i++)
            checksum += (uint32_t)C[i][(i * 7 + it) % MAT_N];

        memcpy(arr, arr_src, sizeof(arr));
        quicksort(arr, SORT_N);
        checksum += (uint32_t)arr[SORT_N / 2] + (uint32_t)arr[it % SORT_N];
    }
    ROI_END();

    /* Verify sort is correct. */
    for (int i = 1; i < SORT_N; i++)
        if (arr[i - 1] > arr[i]) {
            printf("n1_compute: SORT FAILED at %d\n", i);
            return 1;
        }

    printf("n1_compute: scale=%d checksum=%016llx\n", scale,
           (unsigned long long)checksum);
    return 0;
}
