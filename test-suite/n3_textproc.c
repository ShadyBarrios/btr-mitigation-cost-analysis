/*
 * N3 - "Realistic" mixed-control-flow program.
 *
 * A word-frequency counter over synthetic text:
 *   - character-class tokenizer (switch on a lookup table: data-dependent
 *     conditional branches)
 *   - per-token-class handlers called through a function-pointer table
 *     (a small, stable set of indirect call targets, like typical C code)
 *   - open-addressing hash table with FNV-1a hashing (unpredictable branches
 *     on probe hits/misses, irregular memory access)
 *   - final top-K selection over the table
 *
 * Exercises the branch predictor, including the BTB/indirect predictor, the
 * way ordinary software does, without code churn. Expected overhead: small.
 *
 * Usage: n3_textproc [scale]
 */
#include "common.h"
#include <string.h>

#define TEXT_BYTES   (1 << 20)   /* 1 MiB of synthetic text */
#define VOCAB_SIZE   2048
#define MAX_WORD     16
#define HT_SIZE      4096        /* power of two, > VOCAB_SIZE */
#define TOP_K        8

/* ------------------------------------------------------------------------ */
/* Synthetic input                                                          */
/* ------------------------------------------------------------------------ */

static char text[TEXT_BYTES + 1];
static char vocab[VOCAB_SIZE][MAX_WORD + 1];
static int  vocab_len[VOCAB_SIZE];

static void build_vocab(uint64_t *seed)
{
    static const char letters[] = "etaoinshrdlcumwfgypbvkjxqz";
    for (int i = 0; i < VOCAB_SIZE; i++) {
        int len = 2 + (int)(rng_next(seed) % 9);          /* 2..10 chars */
        for (int c = 0; c < len; c++) {
            /* Skew toward common letters. */
            uint64_t r = rng_next(seed);
            int idx = (int)((r % 26) * (r % 26) / 26);
            vocab[i][c] = letters[idx];
        }
        vocab[i][len] = '\0';
        vocab_len[i] = len;
    }
}

/* Zipf-like word choice: low indices are much more frequent. */
static int pick_word(uint64_t *seed)
{
    uint64_t r = rng_next(seed) % ((uint64_t)VOCAB_SIZE * VOCAB_SIZE);
    uint64_t lo = 0, hi = VOCAB_SIZE;
    /* integer sqrt via binary search -> quadratic skew */
    while (lo + 1 < hi) {
        uint64_t mid = (lo + hi) / 2;
        if (mid * mid <= r) lo = mid; else hi = mid;
    }
    return (int)(VOCAB_SIZE - 1 - lo);
}

static void build_text(uint64_t *seed)
{
    static const char puncts[] = ".,;:!?()\"-";
    size_t pos = 0;
    while (pos < TEXT_BYTES - (MAX_WORD + 4)) {
        uint64_t r = rng_next(seed) % 100;
        if (r < 82) {                                   /* word */
            int w = pick_word(seed);
            int cap = (rng_next(seed) % 10) == 0;
            for (int c = 0; c < vocab_len[w]; c++)
                text[pos++] = (cap && c == 0) ? (char)(vocab[w][c] - 32) : vocab[w][c];
        } else if (r < 92) {                            /* number */
            int digits = 1 + (int)(rng_next(seed) % 5);
            for (int d = 0; d < digits; d++)
                text[pos++] = (char)('0' + rng_next(seed) % 10);
        } else {                                        /* punctuation */
            text[pos++] = puncts[rng_next(seed) % (sizeof(puncts) - 1)];
        }
        text[pos++] = (rng_next(seed) % 12 == 0) ? '\n' : ' ';
    }
    while (pos < TEXT_BYTES) text[pos++] = ' ';
    text[TEXT_BYTES] = '\0';
}

/* ------------------------------------------------------------------------ */
/* Character classes                                                        */
/* ------------------------------------------------------------------------ */

enum { CC_SPACE, CC_ALPHA, CC_DIGIT, CC_PUNCT, CC_OTHER };
static uint8_t cclass[256];

static void build_cclass(void)
{
    for (int c = 0; c < 256; c++) {
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r') cclass[c] = CC_SPACE;
        else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) cclass[c] = CC_ALPHA;
        else if (c >= '0' && c <= '9') cclass[c] = CC_DIGIT;
        else if (c >= 33 && c <= 126) cclass[c] = CC_PUNCT;
        else cclass[c] = CC_OTHER;
    }
}

/* ------------------------------------------------------------------------ */
/* Hash table                                                               */
/* ------------------------------------------------------------------------ */

typedef struct {
    char     key[MAX_WORD + 1];
    uint8_t  len;
    uint32_t count;
} entry_t;

static entry_t table[HT_SIZE];
static int     table_used;

static uint32_t fnv1a(const char *s, int len)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < len; i++) {
        h ^= (uint8_t)s[i];
        h *= 16777619u;
    }
    return h;
}

static int key_eq(const entry_t *e, const char *s, int len)
{
    if (e->len != len) return 0;
    for (int i = 0; i < len; i++)
        if (e->key[i] != s[i]) return 0;
    return 1;
}

static void ht_add(const char *s, int len)
{
    uint32_t idx = fnv1a(s, len) & (HT_SIZE - 1);
    for (;;) {
        entry_t *e = &table[idx];
        if (e->len == 0) {
            for (int i = 0; i < len; i++) e->key[i] = s[i];
            e->key[len] = '\0';
            e->len = (uint8_t)len;
            e->count = 1;
            table_used++;
            return;
        }
        if (key_eq(e, s, len)) {
            e->count++;
            return;
        }
        idx = (idx + 1) & (HT_SIZE - 1);
    }
}

/* ------------------------------------------------------------------------ */
/* Token handlers (called indirectly)                                       */
/* ------------------------------------------------------------------------ */

typedef struct {
    uint64_t words, numbers, puncts, others;
    uint64_t number_sum;
    uint64_t punct_mix;
} stats_t;

typedef void (*handler_fn)(const char *tok, int len, stats_t *st);

static void handle_word(const char *tok, int len, stats_t *st)
{
    char lower[MAX_WORD + 1];
    if (len > MAX_WORD) len = MAX_WORD;
    for (int i = 0; i < len; i++) {
        char c = tok[i];
        lower[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
    }
    ht_add(lower, len);
    st->words++;
}

static void handle_number(const char *tok, int len, stats_t *st)
{
    uint64_t v = 0;
    for (int i = 0; i < len; i++)
        v = v * 10 + (uint64_t)(tok[i] - '0');
    st->number_sum += v;
    st->numbers++;
}

static void handle_punct(const char *tok, int len, stats_t *st)
{
    (void)len;
    st->punct_mix = (st->punct_mix << 5) ^ (st->punct_mix >> 3) ^ (uint8_t)tok[0];
    st->puncts++;
}

static void handle_other(const char *tok, int len, stats_t *st)
{
    (void)tok; (void)len;
    st->others++;
}

static handler_fn handlers[] = {
    [CC_SPACE] = handle_other,   /* never dispatched */
    [CC_ALPHA] = handle_word,
    [CC_DIGIT] = handle_number,
    [CC_PUNCT] = handle_punct,
    [CC_OTHER] = handle_other,
};

/* ------------------------------------------------------------------------ */
/* Tokenizer                                                                */
/* ------------------------------------------------------------------------ */

static void tokenize(const char *s, size_t n, stats_t *st)
{
    size_t i = 0;
    while (i < n) {
        uint8_t cls = cclass[(uint8_t)s[i]];
        size_t start = i;
        switch (cls) {
        case CC_SPACE:
            i++;
            continue;
        case CC_ALPHA:
            while (i < n && cclass[(uint8_t)s[i]] == CC_ALPHA) i++;
            break;
        case CC_DIGIT:
            while (i < n && cclass[(uint8_t)s[i]] == CC_DIGIT) i++;
            break;
        case CC_PUNCT:   /* single-char punctuation tokens */
        default:
            i++;
            break;
        }
        handlers[cls](s + start, (int)(i - start), st);
    }
}

/* ------------------------------------------------------------------------ */
/* Top-K                                                                    */
/* ------------------------------------------------------------------------ */

static void top_k(int out[TOP_K])
{
    for (int k = 0; k < TOP_K; k++) out[k] = -1;
    for (int i = 0; i < HT_SIZE; i++) {
        if (table[i].len == 0) continue;
        uint32_t c = table[i].count;
        int pos = TOP_K;
        while (pos > 0 && (out[pos - 1] < 0 || table[out[pos - 1]].count < c))
            pos--;
        if (pos < TOP_K) {
            for (int k = TOP_K - 1; k > pos; k--) out[k] = out[k - 1];
            out[pos] = i;
        }
    }
}

int main(int argc, char **argv)
{
    int scale = suite_scale(argc, argv);
    uint64_t seed = 0xBADC0DEULL;

    /* ---- setup (not measured) ---- */
    build_cclass();
    build_vocab(&seed);
    build_text(&seed);

    stats_t st = {0};
    int top[TOP_K];
    uint64_t checksum = 0;

    ROI_BEGIN();
    for (int it = 0; it < scale; it++) {
        memset(table, 0, sizeof(table));
        table_used = 0;
        tokenize(text, TEXT_BYTES, &st);
        top_k(top);
        for (int k = 0; k < TOP_K; k++)
            if (top[k] >= 0)
                checksum = checksum * 31 + table[top[k]].count;
    }
    ROI_END();

    printf("n3_textproc: scale=%d words=%llu numbers=%llu puncts=%llu unique=%d\n",
           scale, (unsigned long long)st.words, (unsigned long long)st.numbers,
           (unsigned long long)st.puncts, table_used);
    printf("n3_textproc: top:");
    for (int k = 0; k < TOP_K && top[k] >= 0; k++)
        printf(" %s(%u)", table[top[k]].key, table[top[k]].count);
    printf("\n");
    printf("n3_textproc: checksum=%016llx numsum=%016llx punct=%016llx\n",
           (unsigned long long)checksum, (unsigned long long)st.number_sum,
           (unsigned long long)st.punct_mix);
    return 0;
}
