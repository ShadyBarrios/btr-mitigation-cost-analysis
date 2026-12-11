/*
 * T1 - Targeted: predictable indirect dispatch (indirect predictor re-warm).
 *
 * A small register-VM interpreter that dispatches every bytecode through a
 * function-pointer table from a single call site (CallIndirect). The bytecode
 * program is a fixed nested loop, so the sequence of dispatch targets repeats
 * with a short period and is fully learnable by a path-history indirect
 * predictor: on the baseline, indirect mispredictions should be close to 0.
 *
 * The BTR full-flush patch calls iPred->reset() (and clears the BTB) every N
 * branch-predictor lookups, throwing that learned state away. Unlike the
 * random-dispatch indirect_workload (which the predictor never learns anyway),
 * this test measures the cost of losing *useful* indirect-predictor state, the
 * common case for interpreters, virtual calls and switch-based state machines.
 *
 * Stats to compare (baseline vs. BTR_FLUSH_EVERY=N):
 *   system.cpu.branchPred.btrFullFlushes
 *   system.cpu.branchPred.indirectMispredicted / indirectMisses
 *   system.cpu.branchPred.corrected_0::CallIndirect
 *   system.cpu.numCycles, system.cpu.ipc
 *
 * Usage: t1_indirect_interp [scale]
 */
#include "common.h"

enum { OP_LDI, OP_ADD, OP_MULADD, OP_XOR, OP_ROTL, OP_DEC, OP_JNZ, OP_HALT,
       NUM_OPS };

#define PC_HALT   UINT32_MAX
#define INNER_N   64
#define OUTER_N   8192

typedef struct {
    uint8_t  op, a, b;
    int64_t  imm;
} insn_t;

typedef struct {
    uint64_t r[4];
} vm_t;

typedef uint32_t (*op_fn)(vm_t *, const insn_t *, uint32_t);

#define HANDLER __attribute__((noinline, noclone))

HANDLER static uint32_t op_ldi(vm_t *vm, const insn_t *in, uint32_t pc)
{ vm->r[in->a] = (uint64_t)in->imm; return pc + 1; }

HANDLER static uint32_t op_add(vm_t *vm, const insn_t *in, uint32_t pc)
{ vm->r[in->a] += vm->r[in->b]; return pc + 1; }

HANDLER static uint32_t op_muladd(vm_t *vm, const insn_t *in, uint32_t pc)
{ vm->r[in->a] = vm->r[in->a] * (uint64_t)in->imm + 1; return pc + 1; }

HANDLER static uint32_t op_xor(vm_t *vm, const insn_t *in, uint32_t pc)
{ vm->r[in->a] ^= vm->r[in->b]; return pc + 1; }

HANDLER static uint32_t op_rotl(vm_t *vm, const insn_t *in, uint32_t pc)
{
    uint64_t v = vm->r[in->a];
    unsigned s = (unsigned)in->imm & 63;
    vm->r[in->a] = (v << s) | (v >> ((64 - s) & 63));
    return pc + 1;
}

HANDLER static uint32_t op_dec(vm_t *vm, const insn_t *in, uint32_t pc)
{ vm->r[in->a]--; return pc + 1; }

HANDLER static uint32_t op_jnz(vm_t *vm, const insn_t *in, uint32_t pc)
{ return vm->r[in->a] ? (uint32_t)in->imm : pc + 1; }

HANDLER static uint32_t op_halt(vm_t *vm, const insn_t *in, uint32_t pc)
{ (void)vm; (void)in; (void)pc; return PC_HALT; }

/* Non-const so the compiler cannot resolve dispatch targets statically. */
static op_fn dispatch[NUM_OPS] = {
    op_ldi, op_add, op_muladd, op_xor, op_rotl, op_dec, op_jnz, op_halt
};

static insn_t prog[16];

/*
 *  0: LDI    r0, outer
 *  1: LDI    r1, 0
 *  2: LDI    r2, 1
 *  3: LDI    r3, INNER_N        <- outer loop
 *  4: ADD    r1, r2             <- inner loop
 *  5: MULADD r2, 5
 *  6: XOR    r1, r2
 *  7: ROTL   r1, 7
 *  8: DEC    r3
 *  9: JNZ    r3, 4
 * 10: ADD    r1, r0
 * 11: DEC    r0
 * 12: JNZ    r0, 3
 * 13: HALT
 */
static void build_program(uint64_t outer)
{
    const insn_t p[] = {
        { OP_LDI,    0, 0, (int64_t)outer },
        { OP_LDI,    1, 0, 0 },
        { OP_LDI,    2, 0, 1 },
        { OP_LDI,    3, 0, INNER_N },
        { OP_ADD,    1, 2, 0 },
        { OP_MULADD, 2, 0, 5 },
        { OP_XOR,    1, 2, 0 },
        { OP_ROTL,   1, 0, 7 },
        { OP_DEC,    3, 0, 0 },
        { OP_JNZ,    3, 0, 4 },
        { OP_ADD,    1, 0, 0 },
        { OP_DEC,    0, 0, 0 },
        { OP_JNZ,    0, 0, 3 },
        { OP_HALT,   0, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof(p) / sizeof(p[0]); i++)
        prog[i] = p[i];
}

/* Same computation in plain C, used to verify the interpreter. */
static uint64_t reference(uint64_t outer)
{
    uint64_t r0 = outer, r1 = 0, r2 = 1;
    do {
        uint64_t r3 = INNER_N;
        do {
            r1 += r2;
            r2 = r2 * 5 + 1;
            r1 ^= r2;
            r1 = (r1 << 7) | (r1 >> 57);
        } while (--r3);
        r1 += r0;
    } while (--r0);
    return r1;
}

int main(int argc, char **argv)
{
    int scale = suite_scale(argc, argv);
    uint64_t outer = (uint64_t)OUTER_N * (uint64_t)scale;

    /* ---- setup (not measured) ---- */
    build_program(outer);
    vm_t vm = { { 0, 0, 0, 0 } };
    uint64_t dispatches = 0;

    ROI_BEGIN();
    uint32_t pc = 0;
    while (pc != PC_HALT) {
        const insn_t *in = &prog[pc];
        pc = dispatch[in->op](&vm, in, pc);   /* the measured indirect call */
        dispatches++;
    }
    ROI_END();

    uint64_t expect = reference(outer);
    if (vm.r[1] != expect) {
        printf("t1_indirect_interp: MISMATCH got=%016llx expect=%016llx\n",
               (unsigned long long)vm.r[1], (unsigned long long)expect);
        return 1;
    }

    printf("t1_indirect_interp: scale=%d dispatches=%llu checksum=%016llx\n",
           scale, (unsigned long long)dispatches, (unsigned long long)vm.r[1]);
    return 0;
}
