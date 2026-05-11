/* test_ipickl.c — round-trip tests for ipickl.c
 *
 * Mirrors the Python _run_self_tests() cases exactly, plus extras.
 * Each test encodes a value, decodes it, and verifies equality.
 *
 * Build:
 *   gcc -Wall -Wextra -o test_ipickl test_ipickl.c ipickl.c bigint.c
 *
 * ipickl project — MIT Licence — G. Eckersley
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "ipickl.h"

/* =========================================================================
 * Test infrastructure
 * ========================================================================= */

static int  g_tests  = 0;
static int  g_passed = 0;
static int  g_failed = 0;

static void test_pass(const char *name)
{
    g_tests++; g_passed++;
    printf("  PASS  %s\n", name);
}

static void test_fail(const char *name, const char *reason)
{
    g_tests++; g_failed++;
    printf("  FAIL  %s  (%s)\n", name, reason);
}

#define FAIL(name, reason) do { test_fail(name, reason); return; } while(0)

/* =========================================================================
 * Value equality (recursive)
 * ========================================================================= */

static int val_equal(const ipickl_val_t *a, const ipickl_val_t *b);

static int bigint_equal(const bigint_t *a, const bigint_t *b)
{
    return bigint_cmp(a, b) == 0;
}

static int val_equal(const ipickl_val_t *a, const ipickl_val_t *b)
{
    if (!a || !b) return a == b;
    if (a->tag != b->tag) return 0;
    switch (a->tag) {
        case IPICKL_TAG_NONE:
            return 1;
        case IPICKL_TAG_POS_INT:
        case IPICKL_TAG_NEG_INT:
            return bigint_equal(&a->integer, &b->integer);
        case IPICKL_TAG_STR:
            if (a->str.len != b->str.len) return 0;
            for (size_t i = 0; i < a->str.len; i++)
                if (a->str.cp[i] != b->str.cp[i]) return 0;
            return 1;
        case IPICKL_TAG_SEQ:
            if (a->seq.len != b->seq.len) return 0;
            for (size_t i = 0; i < a->seq.len; i++)
                if (!val_equal(a->seq.items[i], b->seq.items[i])) return 0;
            return 1;
        case IPICKL_TAG_DICT:
            if (a->dict.len != b->dict.len) return 0;
            for (size_t i = 0; i < a->dict.len; i++) {
                if (!val_equal(a->dict.keys[i], b->dict.keys[i])) return 0;
                if (!val_equal(a->dict.vals[i], b->dict.vals[i])) return 0;
            }
            return 1;
        case IPICKL_TAG_FRAC_POS:
        case IPICKL_TAG_FRAC_NEG:
            return bigint_equal(&a->frac.numer, &b->frac.numer) &&
                   bigint_equal(&a->frac.denom, &b->frac.denom);
        default:
            return 0;
    }
}

/* =========================================================================
 * Core round-trip helper
 * ========================================================================= */

static uint8_t enc_buf[65536];

static void roundtrip(const char *name, ipickl_val_t *val)
{
    if (!val) { FAIL(name, "constructor returned NULL"); }

    /* Encode */
    size_t enc_len = ipickl_encode(val, enc_buf, sizeof(enc_buf));
    if (!enc_len) {
        ipickl_free(val);
        FAIL(name, "encode returned 0");
    }

    /* Decode */
    size_t consumed = 0;
    ipickl_val_t *dec = ipickl_decode(enc_buf, enc_len, &consumed);
    if (!dec) {
        ipickl_free(val);
        FAIL(name, "decode returned NULL");
    }
    if (consumed != enc_len) {
        ipickl_free(val); ipickl_free(dec);
        FAIL(name, "consumed != enc_len");
    }

    /* Compare */
    if (!val_equal(val, dec)) {
        ipickl_free(val); ipickl_free(dec);
        FAIL(name, "round-trip value mismatch");
    }

    ipickl_free(val);
    ipickl_free(dec);
    test_pass(name);
}

/* =========================================================================
 * Helpers to build test values
 * ========================================================================= */

/* Build a bigint_t from a uint64 value */
static bigint_t bigint_from_u64(uint64_t v)
{
    bigint_t x = {0, NULL};
    if (v == 0) return x;
    uint16_t limbs[4];
    uint16_t n = 0;
    while (v && n < 4) { limbs[n++] = (uint16_t)(v & 0xFFFFu); v >>= 16; }
    if (!bigint_alloc(&x, n)) return x;
    memcpy(x.limb, limbs, n * sizeof(uint16_t));
    x.n = n;
    bigint_norm(&x);
    return x;
}

/* =========================================================================
 * Tests: None
 * ========================================================================= */

static void test_none(void)
{
    printf("\n-- None --\n");
    roundtrip("none", ipickl_new_none());
}

/* =========================================================================
 * Tests: Integers
 * ========================================================================= */

static void test_integers(void)
{
    printf("\n-- Integers --\n");

    /* Matches Python test_values: 0, 1, -1, 123456789, -987654321 */
    roundtrip("int 0",          ipickl_new_uint(0));
    roundtrip("int 1",          ipickl_new_uint(1));
    roundtrip("int -1",         ipickl_new_int32(-1));
    roundtrip("int 123456789",  ipickl_new_uint(123456789));
    roundtrip("int -987654321", ipickl_new_int32(-987654321));

    /* Edge cases */
    roundtrip("int 127",         ipickl_new_uint(127));
    roundtrip("int 128",         ipickl_new_uint(128));
    roundtrip("int 255",         ipickl_new_uint(255));
    roundtrip("int 256",         ipickl_new_uint(256));
    roundtrip("int 0xFFFF",      ipickl_new_uint(0xFFFFu));
    roundtrip("int 0x10000",     ipickl_new_uint(0x10000u));
    roundtrip("int 0xFFFFFFFF",  ipickl_new_uint(0xFFFFFFFFu));
    roundtrip("int -0x7FFFFFFF", ipickl_new_int32(-0x7FFFFFFF));

    /* Large integers (bigint) */
    {
        bigint_t mag = bigint_from_u64(0x0123456789ABCDEFull);
        ipickl_val_t *v = ipickl_new_bigint(&mag, 0);
        bigint_free(&mag);
        roundtrip("bigint +0x0123456789ABCDEF", v);
    }
    {
        bigint_t mag = bigint_from_u64(0x0123456789ABCDEFull);
        ipickl_val_t *v = ipickl_new_bigint(&mag, 1);
        bigint_free(&mag);
        roundtrip("bigint -0x0123456789ABCDEF", v);
    }
    {
        bigint_t mag = bigint_from_u64(0xFFFFFFFFFFFFFFFFull);
        ipickl_val_t *v = ipickl_new_bigint(&mag, 0);
        bigint_free(&mag);
        roundtrip("bigint 0xFFFFFFFFFFFFFFFF", v);
    }
}

/* =========================================================================
 * Tests: Booleans (encoded as 0/1 integer per spec)
 * ========================================================================= */

static void test_booleans(void)
{
    printf("\n-- Booleans (as integers) --\n");
    roundtrip("bool True  (1)", ipickl_new_uint(1));
    roundtrip("bool False (0)", ipickl_new_uint(0));
}

/* =========================================================================
 * Tests: Strings
 * ========================================================================= */

static void test_strings(void)
{
    printf("\n-- Strings --\n");

    /* Matches Python: "", "hello", "hé𝄞" */
    roundtrip("str empty",  ipickl_new_str_utf8(""));
    roundtrip("str hello",  ipickl_new_str_utf8("hello"));

    /* "hé𝄞" — codepoints: 0x68, 0xE9, 0x1D11E */
    {
        uint32_t cp[] = { 0x68, 0xE9, 0x1D11E };
        roundtrip("str hé𝄞", ipickl_new_str_cp(cp, 3));
    }

    /* ASCII printable range */
    {
        uint32_t cp[95];
        for (int i = 0; i < 95; i++) cp[i] = (uint32_t)(32 + i);
        roundtrip("str ASCII printable", ipickl_new_str_cp(cp, 95));
    }

    /* Single high codepoint */
    {
        uint32_t cp[] = { 0x10FFFF };
        roundtrip("str max codepoint", ipickl_new_str_cp(cp, 1));
    }
}

/* =========================================================================
 * Tests: Sequences
 * ========================================================================= */

static void test_sequences(void)
{
    printf("\n-- Sequences --\n");

    /* Matches Python: [], [1,2,3], ["a","b","c"], [Frac(1,3), Frac(-2,5)] */

    /* Empty list */
    {
        roundtrip("seq []", ipickl_new_seq(NULL, 0));
    }

    /* [1, 2, 3] */
    {
        ipickl_val_t **items = malloc(3 * sizeof(ipickl_val_t*));
        items[0] = ipickl_new_uint(1);
        items[1] = ipickl_new_uint(2);
        items[2] = ipickl_new_uint(3);
        roundtrip("seq [1,2,3]", ipickl_new_seq(items, 3));
    }

    /* ["a", "b", "c"] */
    {
        ipickl_val_t **items = malloc(3 * sizeof(ipickl_val_t*));
        items[0] = ipickl_new_str_utf8("a");
        items[1] = ipickl_new_str_utf8("b");
        items[2] = ipickl_new_str_utf8("c");
        roundtrip("seq [\"a\",\"b\",\"c\"]", ipickl_new_seq(items, 3));
    }

    /* [7, 1033, 3] — from Python test */
    {
        ipickl_val_t **items = malloc(3 * sizeof(ipickl_val_t*));
        items[0] = ipickl_new_uint(7);
        items[1] = ipickl_new_uint(1033);
        items[2] = ipickl_new_uint(3);
        roundtrip("seq [7,1033,3]", ipickl_new_seq(items, 3));
    }

    /* Nested sequence [[1,2],[3,4]] */
    {
        ipickl_val_t **inner1 = malloc(2 * sizeof(ipickl_val_t*));
        inner1[0] = ipickl_new_uint(1);
        inner1[1] = ipickl_new_uint(2);

        ipickl_val_t **inner2 = malloc(2 * sizeof(ipickl_val_t*));
        inner2[0] = ipickl_new_uint(3);
        inner2[1] = ipickl_new_uint(4);

        ipickl_val_t **outer = malloc(2 * sizeof(ipickl_val_t*));
        outer[0] = ipickl_new_seq(inner1, 2);
        outer[1] = ipickl_new_seq(inner2, 2);
        roundtrip("seq [[1,2],[3,4]]", ipickl_new_seq(outer, 2));
    }

    /* Mixed types [1, "hello", None, -42] */
    {
        ipickl_val_t **items = malloc(4 * sizeof(ipickl_val_t*));
        items[0] = ipickl_new_uint(1);
        items[1] = ipickl_new_str_utf8("hello");
        items[2] = ipickl_new_none();
        items[3] = ipickl_new_int32(-42);
        roundtrip("seq mixed types", ipickl_new_seq(items, 4));
    }
}

/* =========================================================================
 * Tests: Dicts
 * ========================================================================= */

static void test_dicts(void)
{
    printf("\n-- Dicts --\n");

    /* Matches Python: {}, {"msg":"hello","nums":[1,2,3]},
     *                 {"nested":{"a":10,"b":[20,30]},"none":None} */

    /* Empty dict */
    {
        roundtrip("dict {}", ipickl_new_dict(NULL, NULL, 0));
    }

    /* {"msg": "hello", "nums": [1,2,3]} */
    {
        ipickl_val_t **keys = malloc(2 * sizeof(ipickl_val_t*));
        ipickl_val_t **vals = malloc(2 * sizeof(ipickl_val_t*));

        keys[0] = ipickl_new_str_utf8("msg");
        vals[0] = ipickl_new_str_utf8("hello");

        ipickl_val_t **nums = malloc(3 * sizeof(ipickl_val_t*));
        nums[0] = ipickl_new_uint(1);
        nums[1] = ipickl_new_uint(2);
        nums[2] = ipickl_new_uint(3);
        keys[1] = ipickl_new_str_utf8("nums");
        vals[1] = ipickl_new_seq(nums, 3);

        roundtrip("dict {msg,nums}", ipickl_new_dict(keys, vals, 2));
    }

    /* {"nested": {"a":10, "b":[20,30]}, "none": None} */
    {
        /* Inner dict {"a":10, "b":[20,30]} */
        ipickl_val_t **ik = malloc(2 * sizeof(ipickl_val_t*));
        ipickl_val_t **iv = malloc(2 * sizeof(ipickl_val_t*));
        ik[0] = ipickl_new_str_utf8("a");
        iv[0] = ipickl_new_uint(10);
        ipickl_val_t **bv = malloc(2 * sizeof(ipickl_val_t*));
        bv[0] = ipickl_new_uint(20);
        bv[1] = ipickl_new_uint(30);
        ik[1] = ipickl_new_str_utf8("b");
        iv[1] = ipickl_new_seq(bv, 2);

        ipickl_val_t **keys = malloc(2 * sizeof(ipickl_val_t*));
        ipickl_val_t **vals = malloc(2 * sizeof(ipickl_val_t*));
        keys[0] = ipickl_new_str_utf8("nested");
        vals[0] = ipickl_new_dict(ik, iv, 2);
        keys[1] = ipickl_new_str_utf8("none");
        vals[1] = ipickl_new_none();

        roundtrip("dict nested", ipickl_new_dict(keys, vals, 2));
    }
}

/* =========================================================================
 * Tests: Fractions
 * ========================================================================= */

static void test_fractions(void)
{
    printf("\n-- Fractions --\n");

    /* Matches Python: Frac(1,2), Frac(-1,2) */

    {
        bigint_t p = {0,NULL}, q = {0,NULL};
        bigint_from_u32(&p, 1);
        bigint_from_u32(&q, 2);
        ipickl_val_t *v = ipickl_new_frac(&p, &q, 0);
        bigint_free(&p); bigint_free(&q);
        roundtrip("frac 1/2", v);
    }
    {
        bigint_t p = {0,NULL}, q = {0,NULL};
        bigint_from_u32(&p, 1);
        bigint_from_u32(&q, 2);
        ipickl_val_t *v = ipickl_new_frac(&p, &q, 1);
        bigint_free(&p); bigint_free(&q);
        roundtrip("frac -1/2", v);
    }
    {
        bigint_t p = {0,NULL}, q = {0,NULL};
        bigint_from_u32(&p, 1);
        bigint_from_u32(&q, 3);
        ipickl_val_t *v = ipickl_new_frac(&p, &q, 0);
        bigint_free(&p); bigint_free(&q);
        roundtrip("frac 1/3", v);
    }
    {
        bigint_t p = {0,NULL}, q = {0,NULL};
        bigint_from_u32(&p, 2);
        bigint_from_u32(&q, 5);
        ipickl_val_t *v = ipickl_new_frac(&p, &q, 1);
        bigint_free(&p); bigint_free(&q);
        roundtrip("frac -2/5", v);
    }
    {
        /* Large fraction */
        bigint_t p = bigint_from_u64(0x0123456789ABCDEFull);
        bigint_t q = bigint_from_u64(0xFEDCBA9876543210ull);
        ipickl_val_t *v = ipickl_new_frac(&p, &q, 0);
        bigint_free(&p); bigint_free(&q);
        roundtrip("frac large", v);
    }
}

/* =========================================================================
 * Tests: Guard edge cases
 * ========================================================================= */

static void test_guard_edge_cases(void)
{
    printf("\n-- Guard edge cases --\n");

    /* Guard value appearing as data (guard = 1 for empty body) */
    {
        /* A sequence containing the integer 1 — guard of empty seq is also 1 */
        ipickl_val_t **items = malloc(sizeof(ipickl_val_t*));
        items[0] = ipickl_new_uint(1);
        roundtrip("seq [1] (guard collision)", ipickl_new_seq(items, 1));
    }

    /* Sequence of zeros */
    {
        ipickl_val_t **items = malloc(4 * sizeof(ipickl_val_t*));
        items[0] = ipickl_new_uint(0);
        items[1] = ipickl_new_uint(0);
        items[2] = ipickl_new_uint(0);
        items[3] = ipickl_new_uint(0);
        roundtrip("seq [0,0,0,0]", ipickl_new_seq(items, 4));
    }

    /* Deeply nested sequence */
    {
        /* [[[42]]] */
        ipickl_val_t **l1 = malloc(sizeof(ipickl_val_t*));
        l1[0] = ipickl_new_uint(42);

        ipickl_val_t **l2 = malloc(sizeof(ipickl_val_t*));
        l2[0] = ipickl_new_seq(l1, 1);

        ipickl_val_t **l3 = malloc(sizeof(ipickl_val_t*));
        l3[0] = ipickl_new_seq(l2, 1);

        roundtrip("seq [[[42]]]", ipickl_new_seq(l3, 1));
    }
}

/* =========================================================================
 * main
 * ========================================================================= */

int main(void)
{
    printf("ipickl C round-trip tests\n");
    printf("=========================\n");

    test_none();
    test_integers();
    test_booleans();
    test_strings();
    test_sequences();
    test_dicts();
    test_fractions();
    test_guard_edge_cases();

    printf("\n=========================\n");
    printf("Results: %d/%d passed", g_passed, g_tests);
    if (g_failed) printf(", %d FAILED", g_failed);
    printf("\n");

    return g_failed ? 1 : 0;
}
