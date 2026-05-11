/* bigint.h — arbitrary precision non-negative integers, 16-bit limbs internally.
 * Public API. Do not depend on internal limb layout outside bigint.c.
 *
 * ipickl project — MIT Licence — G. Eckersley
 */

#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Type ---- */

typedef struct {
    uint16_t  n;      /* number of limbs in use (logical length)     */
    uint16_t *limb;   /* little-endian limbs; canonical zero: n=0, limb=NULL */
} bigint_t;

/* ---- Lifecycle ---- */

/* Initialise to canonical zero (no allocation). */
static inline void bigint_init(bigint_t *x) { if (x) { x->n = 0; x->limb = NULL; } }

/* Free owned limbs and reset to canonical zero. */
void bigint_free(bigint_t *x);

/* Allocate exactly n zero-filled limbs. Frees any existing limbs.
 * Caller should write limbs then call bigint_norm(). */
int  bigint_alloc(bigint_t *x, uint16_t n);

/* Trim high zero limbs; collapse zero to canonical form (limb=NULL, n=0). */
void bigint_norm(bigint_t *x);

/* Deep copy: dst becomes an owned normalised copy of src. Safe if dst==src. */
int  bigint_copy(bigint_t *dst, const bigint_t *src);

/* ---- Comparison ---- */

/* Compare magnitudes. Returns -1, 0, +1. Tolerant of non-canonical zeros. */
int  bigint_cmp(const bigint_t *a, const bigint_t *b);

/* ---- Arithmetic ---- */

/* a = a + b. Returns 1 on success, 0 on OOM. */
int  bigint_add(bigint_t *a, const bigint_t *b);

/* a = a - b. Requires a >= b. Returns 1 on success, 0 if a < b or OOM. */
int  bigint_sub(bigint_t *a, const bigint_t *b);

/* r = a * b. Alias-safe (r may equal a and/or b).
 * Returns 1 on success, 0 on OOM. */
int  bigint_mul(bigint_t *r, const bigint_t *a, const bigint_t *b);

/* a = a * m (small multiplier). Returns 1 on success, 0 on OOM. */
int  bigint_mul_small(bigint_t *a, uint16_t m);

/* a = a + v (small addend). Returns 1 on success, 0 on OOM. */
int  bigint_add_small(bigint_t *a, uint16_t v);

/* a = floor(a / d), *rem = a mod d. d must be >= 1.
 * Returns 1 on success, 0 if d == 0. */
int  bigint_divmod_small(bigint_t *a, uint16_t d, uint16_t *rem);

/* ---- Conversion ---- */

/* Set from uint32. Frees any existing limbs. Produces canonical zero for v==0. */
int  bigint_from_u32(bigint_t *x, uint32_t v);

#ifdef __cplusplus
}
#endif
