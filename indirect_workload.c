// Indirect-branch-heavy workload for BTR mitigation-cost runs.
// Build: gcc -static -O0 -o indirect_workload indirect_workload.c
// Run:   ./indirect_workload [iterations]   (default 2000000)
#include <stdio.h>
#include <stdlib.h>

typedef long (*handler_fn)(long);

#define H(n) static long h##n(long x) { return x + (n + 1) * 3; }
H(0) H(1) H(2) H(3) H(4) H(5) H(6) H(7)
H(8) H(9) H(10) H(11) H(12) H(13) H(14) H(15)
H(16) H(17) H(18) H(19) H(20) H(21) H(22) H(23)
H(24) H(25) H(26) H(27) H(28) H(29) H(30) H(31)

static handler_fn table[32] = {
    h0,h1,h2,h3,h4,h5,h6,h7,h8,h9,h10,h11,h12,h13,h14,h15,
    h16,h17,h18,h19,h20,h21,h22,h23,h24,h25,h26,h27,h28,h29,h30,h31
};

int main(int argc, char **argv) {
    long iterations = (argc > 1) ? atol(argv[1]) : 2000000L;
    long acc = 0;
    unsigned state = 12345u;
    for (long i = 0; i < iterations; i++) {
        // Deterministic pseudo-random dispatch: hard for the indirect
        // predictor, so flushing it shows up in mispredicts/cycles.
        state = state * 1664525u + 1013904223u;
        handler_fn fn = table[(state >> 16) & 31u];
        acc = fn(acc);
        if ((i & 0xFFFF) == 0) acc %= 1000003L;  // keep acc bounded
    }
    printf("indirect_workload iterations=%ld checksum=%ld\n", iterations, acc);
    return 0;
}
