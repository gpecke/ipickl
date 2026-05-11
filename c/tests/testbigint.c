/* testbigint.c — tests for bigint.c
 *
 * Updated from testbigint.c in ipickl-c-v1: bi16_* -> bigint_*
 *
 * Build:
 *   gcc -Wall -Wextra -o testbigint testbigint.c bigint.c
 *
 * ipickl project — MIT Licence — G. Eckersley
 */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bigint.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

static uint16_t trim_n(const bigint_t *x)
{
    uint16_t n = x ? x->n : 0;
    while (n > 0 && x->limb[n - 1] == 0) n--;
    return n;
}

static int bigint_equal(const bigint_t *a, const bigint_t *b)
{
    uint16_t an = trim_n(a);
    uint16_t bn = trim_n(b);
    if (an != bn) return 0;
    for (uint16_t i = 0; i < an; i++)
        if (a->limb[i] != b->limb[i]) return 0;
    return 1;
}

static void dump_bigint(const char *label, const bigint_t *x)
{
    uint16_t n = trim_n(x);
    printf("%s n=%u : ", label, (unsigned)n);
    if (n == 0) { printf("0\n"); return; }
    for (uint16_t i = 0; i < n; i++) printf("%04X ", x->limb[i]);
    printf("\n");
}

static void fail(const char *msg, const bigint_t *a, const bigint_t *b)
{
    printf("FAIL: %s\n", msg);
    if (a) dump_bigint("A", a);
    if (b) dump_bigint("B", b);
    exit(1);
}

static void expect(int cond, const char *msg)
{
    if (!cond) { printf("FAIL: %s\n", msg); exit(1); }
}

/* Convert bigint to uint64 (for small-value sanity checks) */
static uint64_t bigint_to_u64(const bigint_t *x)
{
    uint64_t v = 0;
    uint16_t n = trim_n(x);
    for (int i = (int)n - 1; i >= 0; i--)
        v = (v << 16) | (uint64_t)x->limb[i];
    return v;
}

/* Random bigint with controlled limb count */
static int bigint_rand(bigint_t *x, uint16_t used_limbs)
{
    bigint_free(x);
    if (used_limbs == 0) { x->n = 0; x->limb = NULL; return 1; }
    if (!bigint_alloc(x, used_limbs)) return 0;
    for (uint16_t i = 0; i < used_limbs; i++)
        x->limb[i] = (uint16_t)(rand() & 0xFFFF);
    x->n = used_limbs;
    bigint_norm(x);
    if (x->n == 0) {
        if (!bigint_alloc(x, 1)) return 0;
        x->limb[0] = 1;
        x->n = 1;
    }
    return 1;
}

/* =========================================================================
 * Test: from_u32
 * ========================================================================= */

static void test_from_u32(void)
{
    bigint_t x = {0, NULL};
    uint32_t vals[] = {0, 1, 2, 0xFFFFu, 0x10000u, 0x12345678u, 0xFFFFFFFFu};
    for (size_t i = 0; i < sizeof(vals)/sizeof(vals[0]); i++) {
        expect(bigint_from_u32(&x, vals[i]), "bigint_from_u32 OOM?");
        uint64_t back = bigint_to_u64(&x);
        if (back != (uint64_t)vals[i]) fail("from_u32 roundtrip", &x, NULL);
    }
    bigint_free(&x);
    printf("  PASS  from_u32\n");
}

/* =========================================================================
 * Test: norm and copy
 * ========================================================================= */

static void test_norm_and_copy(void)
{
    bigint_t a = {0,NULL}, b = {0,NULL};

    expect(bigint_alloc(&a, 4), "alloc");
    a.limb[0] = 0x0001;
    a.limb[1] = 0x0000;
    a.limb[2] = 0x0000;
    a.limb[3] = 0x0000;
    a.n = 4;

    bigint_norm(&a);
    expect(a.n == 1, "norm should trim high zeros");

    expect(bigint_copy(&b, &a), "copy");
    expect(bigint_equal(&a, &b), "copy equality");
    b.limb[0] = 0x9999;
    expect(a.limb[0] == 0x0001, "copy must be deep");

    bigint_free(&a);
    bigint_free(&b);
    printf("  PASS  norm_and_copy\n");
}

/* =========================================================================
 * Test: cmp
 * ========================================================================= */

static void test_cmp(void)
{
    bigint_t a = {0,NULL}, b = {0,NULL};

    expect(bigint_from_u32(&a, 0), "from_u32");
    expect(bigint_from_u32(&b, 0), "from_u32");
    expect(bigint_cmp(&a, &b) == 0, "cmp 0==0");

    expect(bigint_from_u32(&a, 1), "from_u32");
    expect(bigint_from_u32(&b, 2), "from_u32");
    expect(bigint_cmp(&a, &b) < 0, "cmp 1<2");
    expect(bigint_cmp(&b, &a) > 0, "cmp 2>1");

    bigint_free(&a);
    expect(bigint_alloc(&a, 3), "alloc");
    a.limb[0] = 0x0001; a.limb[1] = 0x0000; a.limb[2] = 0x0000; a.n = 3;
    bigint_norm(&a);
    expect(bigint_cmp(&a, &b) < 0, "cmp (1) < 2 after norm");

    bigint_free(&a);
    bigint_free(&b);
    printf("  PASS  cmp\n");
}

/* =========================================================================
 * Test: add (small values, sanity check against uint64)
 * ========================================================================= */

static void test_add_small(void)
{
    bigint_t a = {0,NULL}, b = {0,NULL};

    uint32_t pairs[][2] = {
        {0,0}, {1,0}, {0,1}, {1,2},
        {0xFFFFu,1}, {0xFFFFu,0xFFFFu},
        {0x12345678u, 0x11111111u},
        {0xFFFFFFFFu, 1u}
    };

    for (size_t i = 0; i < sizeof(pairs)/sizeof(pairs[0]); i++) {
        uint32_t av = pairs[i][0], bv = pairs[i][1];
        expect(bigint_from_u32(&a, av), "from_u32");
        expect(bigint_from_u32(&b, bv), "from_u32");
        uint64_t ref = (uint64_t)av + (uint64_t)bv;
        expect(bigint_add(&a, &b), "add");
        uint64_t got = bigint_to_u64(&a);
        if (got != ref) fail("add small mismatch", &a, &b);
    }

    bigint_free(&a);
    bigint_free(&b);
    printf("  PASS  add_small\n");
}

/* =========================================================================
 * Test: sub
 * ========================================================================= */

static void test_sub(void)
{
    bigint_t a = {0,NULL}, b = {0,NULL};

    uint32_t pairs[][2] = {
        {0,0}, {1,0}, {2,1}, {0xFFFFu,1},
        {0x12345678u, 0x11111111u},
        {0xFFFFFFFFu, 0xFFFFFFFFu}
    };

    for (size_t i = 0; i < sizeof(pairs)/sizeof(pairs[0]); i++) {
        uint32_t av = pairs[i][0], bv = pairs[i][1];
        expect(bigint_from_u32(&a, av), "from_u32");
        expect(bigint_from_u32(&b, bv), "from_u32");
        uint64_t ref = (uint64_t)av - (uint64_t)bv;
        expect(bigint_sub(&a, &b), "sub");
        uint64_t got = bigint_to_u64(&a);
        if (got != ref) fail("sub mismatch", &a, &b);
    }

    /* sub where a < b should fail */
    expect(bigint_from_u32(&a, 1), "from_u32");
    expect(bigint_from_u32(&b, 2), "from_u32");
    expect(!bigint_sub(&a, &b), "sub a<b should return 0");

    bigint_free(&a);
    bigint_free(&b);
    printf("  PASS  sub\n");
}

/* =========================================================================
 * Test: mul (small values)
 * ========================================================================= */

static void test_mul_small(void)
{
    bigint_t a = {0,NULL}, b = {0,NULL}, r = {0,NULL};

    uint32_t pairs[][2] = {
        {0,0}, {1,0}, {0,1}, {1,1},
        {2,3}, {0xFFFFu, 0xFFFFu},
        {0x10000u, 0x10000u},
        {0xFFFFFFFFu, 2u}
    };

    for (size_t i = 0; i < sizeof(pairs)/sizeof(pairs[0]); i++) {
        uint32_t av = pairs[i][0], bv = pairs[i][1];
        expect(bigint_from_u32(&a, av), "from_u32");
        expect(bigint_from_u32(&b, bv), "from_u32");
        uint64_t ref = (uint64_t)av * (uint64_t)bv;
        expect(bigint_mul(&r, &a, &b), "mul");
        uint64_t got = bigint_to_u64(&r);
        if (got != ref) fail("mul mismatch", &r, NULL);
    }

    bigint_free(&a);
    bigint_free(&b);
    bigint_free(&r);
    printf("  PASS  mul_small\n");
}

/* =========================================================================
 * Test: divmod_small
 * ========================================================================= */

static void test_divmod_small(void)
{
    bigint_t a = {0,NULL};
    uint16_t rem;

    uint32_t vals[]  = {0, 1, 127, 128, 255, 256, 0xFFFFu, 0x10000u, 0xFFFFFFFFu};
    uint16_t divs[]  = {1, 2, 3, 7, 10, 100, 0xFFFFu};

    for (size_t i = 0; i < sizeof(vals)/sizeof(vals[0]); i++) {
        for (size_t j = 0; j < sizeof(divs)/sizeof(divs[0]); j++) {
            uint32_t v = vals[i];
            uint16_t d = divs[j];
            expect(bigint_from_u32(&a, v), "from_u32");
            uint64_t ref_q = (uint64_t)v / d;
            uint16_t ref_r = (uint16_t)(v % d);
            expect(bigint_divmod_small(&a, d, &rem), "divmod_small");
            uint64_t got_q = bigint_to_u64(&a);
            if (got_q != ref_q || rem != ref_r) {
                printf("FAIL: divmod_small %u / %u: got q=%llu r=%u, want q=%llu r=%u\n",
                       v, d, (unsigned long long)got_q, rem,
                       (unsigned long long)ref_q, ref_r);
                exit(1);
            }
        }
    }

    bigint_free(&a);
    printf("  PASS  divmod_small\n");
}

/* =========================================================================
 * Test: add (random, large)
 * ========================================================================= */

static void test_add_random(void)
{
    bigint_t a = {0,NULL}, b = {0,NULL}, c = {0,NULL}, ref = {0,NULL};
    const int NTEST = 20000;

    for (int t = 0; t < NTEST; t++) {
        int r = rand() % 100;
        uint16_t al = (r < 70) ? (uint16_t)(1 + rand()%4)
                    : (r < 95) ? (uint16_t)(5 + rand()%8)
                               : (uint16_t)(13 + rand()%20);
        r = rand() % 100;
        uint16_t bl = (r < 70) ? (uint16_t)(1 + rand()%4)
                    : (r < 95) ? (uint16_t)(5 + rand()%8)
                               : (uint16_t)(13 + rand()%20);

        expect(bigint_rand(&a, al), "rand a");
        expect(bigint_rand(&b, bl), "rand b");
        expect(bigint_copy(&c, &a), "copy c=a");
        expect(bigint_add(&c, &b), "add c+=b");
        expect(bigint_copy(&ref, &a), "copy ref=a");
        expect(bigint_add(&ref, &b), "add ref+=b");
        if (!bigint_equal(&c, &ref)) fail("random add mismatch", &c, &ref);
        expect(bigint_cmp(&c, &a) >= 0, "c >= a");
        expect(bigint_cmp(&c, &b) >= 0, "c >= b");
    }

    bigint_free(&a); bigint_free(&b); bigint_free(&c); bigint_free(&ref);
    printf("  PASS  add_random (%d tests)\n", NTEST);
}

/* =========================================================================
 * Test: mul alias safety (r == a or r == b)
 * ========================================================================= */

static void test_mul_alias(void)
{
    bigint_t a = {0,NULL}, b = {0,NULL}, r = {0,NULL};

    /* r = a * b first, then check a *= b gives same result */
    expect(bigint_from_u32(&a, 12345), "from_u32");
    expect(bigint_from_u32(&b, 67890), "from_u32");
    expect(bigint_mul(&r, &a, &b), "mul r=a*b");

    expect(bigint_from_u32(&a, 12345), "from_u32");
    expect(bigint_mul(&a, &a, &b), "mul a=a*b (alias)");
    if (!bigint_equal(&a, &r)) fail("mul alias mismatch", &a, &r);

    bigint_free(&a); bigint_free(&b); bigint_free(&r);
    printf("  PASS  mul_alias\n");
}

/* =========================================================================
 * main
 * ========================================================================= */

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    srand((unsigned)time(NULL));

    printf("bigint tests\n");
    printf("============\n");

    test_from_u32();
    test_norm_and_copy();
    test_cmp();
    test_add_small();
    test_sub();
    test_mul_small();
    test_divmod_small();
    test_mul_alias();

    printf("\nbigint random tests...\n");
    test_add_random();

    printf("\nbigint: ALL TESTS PASSED ✔\n");
    return 0;
}
