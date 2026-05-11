/* ipickl.h — ipickl C implementation, public API.
 *
 * Supports all types from the ipickl spec v1.1:
 *   None, positive/negative integers (arbitrary precision),
 *   strings (Unicode codepoints), sequences, dicts, fractions.
 *
 * ipickl project — MIT Licence — G. Eckersley
 */

#pragma once
#include <stdint.h>
#include <stddef.h>
#include "bigint.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Tags (match Python spec) ---- */
#define IPICKL_TAG_POS_INT   1u
#define IPICKL_TAG_NEG_INT   2u
#define IPICKL_TAG_SEQ       3u
#define IPICKL_TAG_STR       4u
#define IPICKL_TAG_DICT      8u
#define IPICKL_TAG_NONE      9u
#define IPICKL_TAG_FRAC_NEG  13u
#define IPICKL_TAG_FRAC_POS  15u

/* ---- Value type ---- */

typedef struct ipickl_val ipickl_val_t;

struct ipickl_val {
    uint8_t tag;                        /* one of IPICKL_TAG_* above */
    union {
        bigint_t integer;               /* POS_INT, NEG_INT: magnitude */
        struct {
            uint32_t *cp;               /* STR: Unicode codepoints */
            size_t    len;
        } str;
        struct {
            ipickl_val_t **items;       /* SEQ: heap array of value pointers */
            size_t         len;
        } seq;
        struct {
            ipickl_val_t **keys;        /* DICT: parallel key/value arrays */
            ipickl_val_t **vals;
            size_t         len;
        } dict;
        struct {
            bigint_t numer;             /* FRAC_POS / FRAC_NEG */
            bigint_t denom;
        } frac;
    };
};

/* ---- Encode / Decode ---- */

/* Encode val into out[0..cap-1]. Returns bytes written, 0 on error.
 * Top-level value has no surrounding guard (per spec). */
size_t ipickl_encode(const ipickl_val_t *val, uint8_t *out, size_t cap);

/* Decode one value from in[0..len-1]. Returns allocated value, NULL on error.
 * *consumed is set to bytes consumed. Caller must call ipickl_free(). */
ipickl_val_t *ipickl_decode(const uint8_t *in, size_t len, size_t *consumed);

/* Recursively free a value returned by ipickl_decode() or a constructor.
 * Safe to call with NULL. */
void ipickl_free(ipickl_val_t *val);

/* ---- Constructors ---- */
/* All constructors return NULL on OOM. Caller owns result; free with ipickl_free(). */

ipickl_val_t *ipickl_new_none(void);

/* Integer from uint32 (always positive). */
ipickl_val_t *ipickl_new_uint(uint32_t v);

/* Signed 32-bit integer. */
ipickl_val_t *ipickl_new_int32(int32_t v);

/* Integer from bigint magnitude + sign. Does not take ownership of mag. */
ipickl_val_t *ipickl_new_bigint(const bigint_t *mag, int negative);

/* String from UTF-8 (NULL-terminated). */
ipickl_val_t *ipickl_new_str_utf8(const char *s);

/* String from Unicode codepoint array. Does not take ownership of cp. */
ipickl_val_t *ipickl_new_str_cp(const uint32_t *cp, size_t len);

/* Sequence. Takes ownership of items array and each value pointer within it.
 * items must be a heap-allocated array of len value pointers. */
ipickl_val_t *ipickl_new_seq(ipickl_val_t **items, size_t len);

/* Dict. Takes ownership of keys and vals arrays and each pointer within them. */
ipickl_val_t *ipickl_new_dict(ipickl_val_t **keys, ipickl_val_t **vals, size_t len);

/* Fraction (positive or negative). Does not take ownership of p or q. */
ipickl_val_t *ipickl_new_frac(const bigint_t *p, const bigint_t *q, int negative);

/* ---- Display (ipickl_str.c) ---- */

/* Render val as a human-readable ASCII string into out[0..cap-1].
 * Mirrors Python gb3.py vtostr() conventions:
 *   None → *None*, integers → 0x..., strings → "quoted",
 *   lists → [a,b,c], dicts → {key=val,...}, fractions → Frac(p,q)
 * Always null-terminates. Returns chars written (excl. null), 0 on error. */
size_t ipickl_to_str(const ipickl_val_t *val, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
