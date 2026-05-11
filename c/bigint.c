/* bigint.c — arbitrary precision non-negative integers, 16-bit limbs internally.
 *
 * ipickl project — MIT Licence — G. Eckersley
 */

#include "bigint.h"
#include <stdlib.h>
#include <string.h>

/* ---- Lifecycle ---- */

void bigint_free(bigint_t *x) {
    if (!x) return;
    free(x->limb);
    x->limb = NULL;
    x->n = 0;
}

int bigint_alloc(bigint_t *x, uint16_t n) {
    if (!x) return 0;
    bigint_free(x);
    if (n == 0) return 1;
    x->limb = (uint16_t*)calloc((size_t)n, sizeof(uint16_t));
    if (!x->limb) { x->n = 0; return 0; }
    x->n = n;
    return 1;
}

void bigint_norm(bigint_t *x) {
    if (!x) return;
    if (!x->limb || x->n == 0) {
        if (x->limb) { free(x->limb); x->limb = NULL; }
        x->n = 0;
        return;
    }
    while (x->n > 0 && x->limb[x->n - 1] == 0) x->n--;
    if (x->n == 0) { free(x->limb); x->limb = NULL; }
}

int bigint_copy(bigint_t *dst, const bigint_t *src) {
    if (!dst) return 0;
    if (dst == src) { bigint_norm(dst); return 1; }
    if (!src || !src->limb || src->n == 0) { bigint_free(dst); return 1; }

    uint16_t n = src->n;
    while (n > 0 && src->limb[n - 1] == 0) n--;
    if (n == 0) { bigint_free(dst); return 1; }

    uint16_t *p = (uint16_t*)calloc((size_t)n, sizeof(uint16_t));
    if (!p) return 0;
    memcpy(p, src->limb, (size_t)n * sizeof(uint16_t));
    bigint_free(dst);
    dst->limb = p;
    dst->n = n;
    return 1;
}

/* ---- Comparison ---- */

int bigint_cmp(const bigint_t *a, const bigint_t *b) {
    uint16_t an = (a && a->limb) ? a->n : 0;
    uint16_t bn = (b && b->limb) ? b->n : 0;
    while (an > 0 && a->limb[an - 1] == 0) an--;
    while (bn > 0 && b->limb[bn - 1] == 0) bn--;
    if (an < bn) return -1;
    if (an > bn) return  1;
    for (uint16_t i = an; i-- > 0; ) {
        if (a->limb[i] < b->limb[i]) return -1;
        if (a->limb[i] > b->limb[i]) return  1;
    }
    return 0;
}

/* ---- Arithmetic ---- */

int bigint_add(bigint_t *a, const bigint_t *b) {
    if (!a || !b) return 0;
    uint16_t an = (a->limb) ? a->n : 0;
    uint16_t bn = (b->limb) ? b->n : 0;
    while (an > 0 && a->limb[an - 1] == 0) an--;
    while (bn > 0 && b->limb[bn - 1] == 0) bn--;
    if (bn == 0) { bigint_norm(a); return 1; }
    if (an == 0) return bigint_copy(a, b);

    uint16_t rn = (an > bn) ? an : bn;
    uint16_t need = (uint16_t)(rn + 1);
    uint16_t *nl = (uint16_t*)realloc(a->limb, (size_t)need * sizeof(uint16_t));
    if (!nl) return 0;
    if (need > a->n) memset(nl + a->n, 0, (size_t)(need - a->n) * sizeof(uint16_t));
    a->limb = nl;

    uint32_t carry = 0;
    for (uint16_t i = 0; i < rn; i++) {
        uint32_t av = (i < an) ? a->limb[i] : 0;
        uint32_t bv = (i < bn) ? b->limb[i] : 0;
        uint32_t sum = av + bv + carry;
        a->limb[i] = (uint16_t)(sum & 0xFFFFu);
        carry = sum >> 16;
    }
    a->limb[rn] = (uint16_t)carry;
    a->n = need;
    bigint_norm(a);
    return 1;
}

int bigint_sub(bigint_t *a, const bigint_t *b) {
    if (!a || !b) return 0;
    uint16_t an = (a->limb) ? a->n : 0;
    uint16_t bn = (b->limb) ? b->n : 0;
    while (an > 0 && a->limb[an - 1] == 0) an--;
    while (bn > 0 && b->limb[bn - 1] == 0) bn--;
    if (bn == 0) { bigint_norm(a); return 1; }
    if (an == 0) return 0;
    if (bigint_cmp(a, b) < 0) return 0;

    uint32_t borrow = 0;
    for (uint16_t i = 0; i < an; i++) {
        uint32_t av = a->limb[i];
        uint32_t bv = (i < bn) ? b->limb[i] : 0;
        uint32_t sub = av - bv - borrow;
        borrow = (av < bv + borrow) ? 1 : 0;
        a->limb[i] = (uint16_t)(sub & 0xFFFFu);
    }
    a->n = an;
    bigint_norm(a);
    return 1;
}

int bigint_mul(bigint_t *r, const bigint_t *a, const bigint_t *b) {
    if (!r) return 0;
    uint16_t an = (a && a->limb) ? a->n : 0;
    uint16_t bn = (b && b->limb) ? b->n : 0;
    while (an > 0 && a->limb[an - 1] == 0) an--;
    while (bn > 0 && b->limb[bn - 1] == 0) bn--;
    if (an == 0 || bn == 0) { bigint_free(r); return 1; }

    bigint_t tmp = {0, NULL};
    bigint_t *out = r;
    if (r == a || r == b) out = &tmp;

    uint32_t rn = (uint32_t)an + (uint32_t)bn;
    if (rn > 0xFFFFu) { if (out == &tmp) bigint_free(&tmp); return 0; }
    if (!bigint_alloc(out, (uint16_t)rn)) { if (out == &tmp) bigint_free(&tmp); return 0; }

    for (uint16_t i = 0; i < an; i++) {
        uint32_t carry = 0;
        for (uint16_t j = 0; j < bn; j++) {
            uint32_t k = (uint32_t)i + (uint32_t)j;
            uint32_t t = (uint32_t)out->limb[k]
                       + (uint32_t)a->limb[i] * (uint32_t)b->limb[j]
                       + carry;
            out->limb[k] = (uint16_t)(t & 0xFFFFu);
            carry = t >> 16;
        }
        out->limb[i + bn] = (uint16_t)((uint32_t)out->limb[i + bn] + carry);
    }
    out->n = (uint16_t)rn;
    bigint_norm(out);

    if (out == &tmp) { bigint_free(r); *r = tmp; }
    return 1;
}

int bigint_mul_small(bigint_t *a, uint16_t m) {
    if (!a) return 0;
    uint16_t an = (a->limb) ? a->n : 0;
    while (an > 0 && a->limb[an - 1] == 0) an--;
    if (m == 0 || an == 0) { bigint_free(a); return 1; }
    if (m == 1) { bigint_norm(a); return 1; }

    uint16_t need = (uint16_t)(an + 1);
    uint16_t *nl = (uint16_t*)realloc(a->limb, (size_t)need * sizeof(uint16_t));
    if (!nl) return 0;
    if (need > a->n) memset(nl + a->n, 0, (size_t)(need - a->n) * sizeof(uint16_t));
    a->limb = nl;

    uint32_t carry = 0;
    for (uint16_t i = 0; i < an; i++) {
        uint32_t prod = (uint32_t)a->limb[i] * (uint32_t)m + carry;
        a->limb[i] = (uint16_t)(prod & 0xFFFFu);
        carry = prod >> 16;
    }
    a->limb[an] = (uint16_t)carry;
    a->n = need;
    bigint_norm(a);
    return 1;
}

int bigint_add_small(bigint_t *a, uint16_t v) {
    if (!a) return 0;
    if (v == 0) { bigint_norm(a); return 1; }
    uint16_t an = (a->limb) ? a->n : 0;
    while (an > 0 && a->limb[an - 1] == 0) an--;
    if (an == 0) return bigint_from_u32(a, (uint32_t)v);

    uint16_t need = (uint16_t)(an + 1);
    uint16_t *nl = (uint16_t*)realloc(a->limb, (size_t)need * sizeof(uint16_t));
    if (!nl) return 0;
    if (need > a->n) memset(nl + a->n, 0, (size_t)(need - a->n) * sizeof(uint16_t));
    a->limb = nl;

    uint32_t carry = v;
    uint16_t i = 0;
    while (carry != 0 && i < an) {
        uint32_t sum = (uint32_t)a->limb[i] + carry;
        a->limb[i] = (uint16_t)(sum & 0xFFFFu);
        carry = sum >> 16;
        i++;
    }
    if (carry != 0) { a->limb[an] = (uint16_t)carry; a->n = need; }
    else a->n = an;
    bigint_norm(a);
    return 1;
}

int bigint_divmod_small(bigint_t *a, uint16_t d, uint16_t *rem) {
    if (!a || d == 0) return 0;
    uint16_t an = (a->limb) ? a->n : 0;
    while (an > 0 && a->limb[an - 1] == 0) an--;
    if (an == 0) { if (rem) *rem = 0; bigint_free(a); return 1; }

    uint32_t r = 0;
    for (uint16_t i = an; i-- > 0; ) {
        uint32_t cur = (r << 16) | (uint32_t)a->limb[i];
        a->limb[i] = (uint16_t)(cur / d);
        r = cur % d;
    }
    a->n = an;
    bigint_norm(a);
    if (rem) *rem = (uint16_t)r;
    return 1;
}

/* ---- Conversion ---- */

int bigint_from_u32(bigint_t *x, uint32_t v) {
    if (!x) return 0;
    if (v == 0) { bigint_free(x); return 1; }
    uint16_t lo = (uint16_t)(v & 0xFFFFu);
    uint16_t hi = (uint16_t)((v >> 16) & 0xFFFFu);
    uint16_t n = (hi != 0) ? 2u : 1u;
    if (!bigint_alloc(x, n)) return 0;
    x->limb[0] = lo;
    if (n == 2u) x->limb[1] = hi;
    bigint_norm(x);
    return 1;
}
