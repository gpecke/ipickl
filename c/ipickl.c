/* ipickl.c — ipickl C implementation.
 *
 * Encoding: two-phase
 *   Phase 1: encode_value() writes to a growable enc_buf_t, tracking the
 *            rep3 integer sum alongside the varint byte stream.
 *   Phase 2: caller copies enc_buf bytes to final output.
 *
 * Decoding: two-phase
 *   Phase 1: varint stream → rep3 integer array (bigint_t[]), verifying guards.
 *   Phase 2: rep3 integer array → ipickl_val_t tree.
 *
 * This mirrors the Python implementation's separation of Stage-1 and Stage-2.
 *
 * ipickl project — MIT Licence — G. Eckersley
 */

#include "ipickl.h"
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Internal limits (adjust for target platform)
 * ========================================================================= */

#define MAX_LIMBS        64u    /* max bigint limbs (~1000 bit numbers)      */
#define MAX_VARINT_BYTES 148u   /* ceil(64*16/7)+1 bytes for largest varint  */
#define MAX_REP3_INTS    4096u  /* max rep3 integers in one guarded block    */
#define MAX_ITEMS        1024u  /* max items in seq or dict                  */
#define ENC_INIT_CAP     128u   /* initial encode buffer capacity (bytes)    */

/* =========================================================================
 * Varint I/O  (base-128, LSB first, continuation bit = high bit)
 * Internally uses bigint_t's u16 limbs, matching bigint.c representation.
 * ========================================================================= */

/* Write bigint *v as a varint into out[0..cap-1].
 * Returns bytes written, 0 on failure. */
static size_t varint_write(const bigint_t *v, uint8_t *out, size_t cap)
{
    if (!v || v->n == 0) {
        if (cap < 1) return 0;
        out[0] = 0x00;
        return 1;
    }

    /* Trim high zero limbs */
    uint16_t n = v->n;
    while (n > 0 && v->limb[n - 1] == 0) n--;
    if (n == 0) {
        if (cap < 1) return 0;
        out[0] = 0x00;
        return 1;
    }

    /* Determine highest set bit */
    uint16_t top = v->limb[n - 1];
    unsigned msb = 15;
    while (msb > 0 && !((top >> msb) & 1u)) msb--;
    size_t total_bits = (size_t)(n - 1) * 16u + msb + 1u;
    size_t groups = (total_bits + 6u) / 7u;
    if (groups == 0) groups = 1;
    if (groups > cap) return 0;

    uint32_t bitbuf = 0;
    unsigned bitcnt = 0;
    uint16_t li = 0;
    size_t oi = 0;

    for (size_t g = 0; g < groups; g++) {
        while (bitcnt < 7 && li < n) {
            bitbuf |= (uint32_t)v->limb[li++] << bitcnt;
            bitcnt += 16;
        }
        uint8_t payload = (uint8_t)(bitbuf & 0x7Fu);
        bitbuf >>= 7;
        bitcnt = (bitcnt >= 7) ? (bitcnt - 7u) : 0;
        out[oi++] = payload | ((g + 1 < groups) ? 0x80u : 0x00u);
    }
    return oi;
}

/* Read one varint from in[0..len-1] into *v.
 * Returns bytes consumed, 0 on error. */
static size_t varint_read(const uint8_t *in, size_t len, bigint_t *v)
{
    uint16_t tmp[MAX_LIMBS];
    uint32_t bitbuf = 0;
    unsigned bitcnt = 0;
    size_t i = 0, n = 0;

    bigint_free(v);

    while (1) {
        if (i >= len || i > MAX_VARINT_BYTES) return 0;
        uint8_t b = in[i++];
        bitbuf |= (uint32_t)(b & 0x7Fu) << bitcnt;
        bitcnt += 7;
        while (bitcnt >= 16) {
            if (n >= MAX_LIMBS) return 0;
            tmp[n++] = (uint16_t)(bitbuf & 0xFFFFu);
            bitbuf >>= 16;
            bitcnt -= 16;
        }
        if (!(b & 0x80u)) break;
    }
    if (bitcnt > 0) {
        if (n >= MAX_LIMBS) return 0;
        tmp[n++] = (uint16_t)(bitbuf & 0xFFFFu);
    }

    /* Trim and store */
    while (n > 0 && tmp[n - 1] == 0) n--;
    if (n == 0) return i; /* zero — v already zeroed by bigint_free */

    if (!bigint_alloc(v, (uint16_t)n)) return 0;
    memcpy(v->limb, tmp, (size_t)n * sizeof(uint16_t));
    v->n = (uint16_t)n;
    return i;
}

/* =========================================================================
 * Growable encode buffer — tracks byte stream and rep3 integer sum together
 * ========================================================================= */

typedef struct {
    uint8_t  *data;
    size_t    len;
    size_t    cap;
    bigint_t  rep3_sum;   /* sum of all rep3 integers written so far */
} enc_buf_t;

static int enc_buf_init(enc_buf_t *b)
{
    b->data = (uint8_t*)malloc(ENC_INIT_CAP);
    if (!b->data) return 0;
    b->len = 0;
    b->cap = ENC_INIT_CAP;
    bigint_init(&b->rep3_sum);
    return 1;
}

static void enc_buf_free(enc_buf_t *b)
{
    free(b->data);
    b->data = NULL;
    bigint_free(&b->rep3_sum);
}

static int enc_buf_grow(enc_buf_t *b, size_t need)
{
    if (b->len + need <= b->cap) return 1;
    size_t nc = b->cap * 2;
    while (nc < b->len + need) nc *= 2;
    uint8_t *p = (uint8_t*)realloc(b->data, nc);
    if (!p) return 0;
    b->data = p;
    b->cap  = nc;
    return 1;
}

/* Write one rep3 integer as a varint and add it to rep3_sum. */
static int enc_buf_write_int(enc_buf_t *b, const bigint_t *v)
{
    uint8_t tmp[MAX_VARINT_BYTES];
    size_t n = varint_write(v, tmp, sizeof(tmp));
    if (!n) return 0;
    if (!enc_buf_grow(b, n)) return 0;
    memcpy(b->data + b->len, tmp, n);
    b->len += n;
    return bigint_add(&b->rep3_sum, v);
}

/* Write a small uint32 as a rep3 integer. */
static int enc_buf_write_u32(enc_buf_t *b, uint32_t v)
{
    bigint_t bi = {0, NULL};
    if (!bigint_from_u32(&bi, v)) return 0;
    int ok = enc_buf_write_int(b, &bi);
    bigint_free(&bi);
    return ok;
}

/* Append raw bytes to buffer (used when merging a child body buffer). */
static int enc_buf_append_bytes(enc_buf_t *b, const uint8_t *data, size_t len)
{
    if (!enc_buf_grow(b, len)) return 0;
    memcpy(b->data + b->len, data, len);
    b->len += len;
    return 1;
}

/* =========================================================================
 * Encode: write tag + guarded body from a pre-built child enc_buf_t.
 *
 * Writes to parent:
 *   tag_varint, guard_varint, body_bytes, guard_varint
 * Updates parent's rep3_sum:
 *   += tag + guard + body_rep3_sum + guard
 * ========================================================================= */

static int enc_write_guarded(enc_buf_t *out, uint32_t tag, enc_buf_t *body)
{
    /* guard = body->rep3_sum + 1 */
    bigint_t guard = {0, NULL};
    if (!bigint_copy(&guard, &body->rep3_sum)) return 0;
    if (!bigint_add_small(&guard, 1)) { bigint_free(&guard); return 0; }

    if (!enc_buf_write_u32(out, tag))          { bigint_free(&guard); return 0; }
    if (!enc_buf_write_int(out, &guard))       { bigint_free(&guard); return 0; }
    if (!enc_buf_append_bytes(out, body->data, body->len)) { bigint_free(&guard); return 0; }
    if (!bigint_add(&out->rep3_sum, &body->rep3_sum))      { bigint_free(&guard); return 0; }
    if (!enc_buf_write_int(out, &guard))       { bigint_free(&guard); return 0; }

    bigint_free(&guard);
    return 1;
}

/* =========================================================================
 * Encode: one value into enc_buf_t
 * ========================================================================= */

static int encode_value(enc_buf_t *out, const ipickl_val_t *val);

static int encode_none(enc_buf_t *out)
{
    return enc_buf_write_u32(out, IPICKL_TAG_NONE);
}

static int encode_integer(enc_buf_t *out, uint8_t tag, const bigint_t *mag)
{
    if (!enc_buf_write_u32(out, tag)) return 0;
    return enc_buf_write_int(out, mag);
}

static int encode_str(enc_buf_t *out, const uint32_t *cp, size_t len)
{
    enc_buf_t body = {0};
    if (!enc_buf_init(&body)) return 0;
    for (size_t i = 0; i < len; i++) {
        if (!enc_buf_write_u32(&body, cp[i])) { enc_buf_free(&body); return 0; }
    }
    int ok = enc_write_guarded(out, IPICKL_TAG_STR, &body);
    enc_buf_free(&body);
    return ok;
}

static int encode_seq(enc_buf_t *out, ipickl_val_t **items, size_t len)
{
    enc_buf_t body = {0};
    if (!enc_buf_init(&body)) return 0;
    for (size_t i = 0; i < len; i++) {
        if (!encode_value(&body, items[i])) { enc_buf_free(&body); return 0; }
    }
    int ok = enc_write_guarded(out, IPICKL_TAG_SEQ, &body);
    enc_buf_free(&body);
    return ok;
}

static int encode_dict(enc_buf_t *out, ipickl_val_t **keys, ipickl_val_t **vals, size_t len)
{
    enc_buf_t body = {0};
    if (!enc_buf_init(&body)) return 0;
    for (size_t i = 0; i < len; i++) {
        if (!encode_value(&body, keys[i])) { enc_buf_free(&body); return 0; }
        if (!encode_value(&body, vals[i])) { enc_buf_free(&body); return 0; }
    }
    int ok = enc_write_guarded(out, IPICKL_TAG_DICT, &body);
    enc_buf_free(&body);
    return ok;
}

static int encode_frac(enc_buf_t *out, uint8_t tag, const bigint_t *p, const bigint_t *q)
{
    if (!enc_buf_write_u32(out, tag)) return 0;
    if (!enc_buf_write_int(out, p))  return 0;
    return enc_buf_write_int(out, q);
}

static int encode_value(enc_buf_t *out, const ipickl_val_t *val)
{
    if (!val) return 0;
    switch (val->tag) {
        case IPICKL_TAG_NONE:
            return encode_none(out);
        case IPICKL_TAG_POS_INT:
            return encode_integer(out, IPICKL_TAG_POS_INT, &val->integer);
        case IPICKL_TAG_NEG_INT:
            return encode_integer(out, IPICKL_TAG_NEG_INT, &val->integer);
        case IPICKL_TAG_STR:
            return encode_str(out, val->str.cp, val->str.len);
        case IPICKL_TAG_SEQ:
            return encode_seq(out, val->seq.items, val->seq.len);
        case IPICKL_TAG_DICT:
            return encode_dict(out, val->dict.keys, val->dict.vals, val->dict.len);
        case IPICKL_TAG_FRAC_POS:
            return encode_frac(out, IPICKL_TAG_FRAC_POS, &val->frac.numer, &val->frac.denom);
        case IPICKL_TAG_FRAC_NEG:
            return encode_frac(out, IPICKL_TAG_FRAC_NEG, &val->frac.numer, &val->frac.denom);
        default:
            return 0;
    }
}

/* =========================================================================
 * Public: ipickl_encode
 * ========================================================================= */

size_t ipickl_encode(const ipickl_val_t *val, uint8_t *out, size_t cap)
{
    enc_buf_t buf = {0};
    if (!enc_buf_init(&buf)) return 0;
    if (!encode_value(&buf, val)) { enc_buf_free(&buf); return 0; }
    if (buf.len > cap)            { enc_buf_free(&buf); return 0; }
    memcpy(out, buf.data, buf.len);
    size_t len = buf.len;
    enc_buf_free(&buf);
    return len;
}

/* =========================================================================
 * Rep3 integer buffer — used during decode phase 1
 * ========================================================================= */

typedef struct {
    bigint_t *ints;
    size_t    n;
    size_t    cap;
} rep3_buf_t;

static int rep3_buf_init(rep3_buf_t *b)
{
    b->ints = (bigint_t*)malloc(16 * sizeof(bigint_t));
    if (!b->ints) return 0;
    b->n   = 0;
    b->cap = 16;
    return 1;
}

static void rep3_buf_free(rep3_buf_t *b)
{
    for (size_t i = 0; i < b->n; i++) bigint_free(&b->ints[i]);
    free(b->ints);
    b->ints = NULL;
    b->n = b->cap = 0;
}

/* Push one bigint_t (moves value, caller must not free it). */
static int rep3_buf_push(rep3_buf_t *b, bigint_t *v)
{
    if (b->n >= MAX_REP3_INTS) return 0;
    if (b->n >= b->cap) {
        size_t nc = b->cap * 2;
        bigint_t *p = (bigint_t*)realloc(b->ints, nc * sizeof(bigint_t));
        if (!p) return 0;
        b->ints = p;
        b->cap  = nc;
    }
    b->ints[b->n++] = *v;
    bigint_init(v); /* caller's copy now zeroed — ownership transferred */
    return 1;
}

/* =========================================================================
 * Decode phase 1 (reference implementation — kept for benchmarking).
 *
 * Alternative to read_guarded_from_rep3(): operates directly on the varint
 * byte stream rather than on a pre-built rep3 integer array. Retained to
 * allow comparison of the two approaches for performance on target hardware.
 *
 * On entry: in[0] is the first byte of the opening guard varint.
 * On return: *consumed = total bytes consumed (guard + body + closing guard).
 *            Body integers are returned (caller must free).
 * ========================================================================= */

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
static rep3_buf_t *read_guarded_body(const uint8_t *in, size_t len, size_t *consumed)
{
    size_t pos = 0, c;

    /* Read opening guard */
    bigint_t guard = {0, NULL};
    c = varint_read(in + pos, len - pos, &guard);
    if (!c) { bigint_free(&guard); return NULL; }
    pos += c;

    /* Accumulate body integers */
    bigint_t acc = {0, NULL};
    rep3_buf_t *body = (rep3_buf_t*)malloc(sizeof(rep3_buf_t));
    if (!body || !rep3_buf_init(body)) {
        free(body); bigint_free(&guard); bigint_free(&acc); return NULL;
    }

    while (1) {
        bigint_t x = {0, NULL};
        c = varint_read(in + pos, len - pos, &x);
        if (!c) goto fail;
        pos += c;

        /* Candidate closing guard: x == guard AND acc+1 == guard */
        if (bigint_cmp(&x, &guard) == 0) {
            bigint_t check = {0, NULL};
            if (!bigint_copy(&check, &acc)) { bigint_free(&x); goto fail; }
            if (!bigint_add_small(&check, 1)) { bigint_free(&check); bigint_free(&x); goto fail; }
            int match = (bigint_cmp(&check, &guard) == 0);
            bigint_free(&check);
            if (match) {
                bigint_free(&x);
                break; /* valid closing guard found */
            }
            /* guard value appeared as data — treat as body item */
        }

        if (!bigint_add(&acc, &x)) { bigint_free(&x); goto fail; }
        if (!rep3_buf_push(body, &x)) { bigint_free(&x); goto fail; }
    }

    bigint_free(&acc);
    bigint_free(&guard);
    *consumed = pos;
    return body;

fail:
    rep3_buf_free(body);
    free(body);
    bigint_free(&acc);
    bigint_free(&guard);
    return NULL;
}
#pragma GCC diagnostic pop

/* =========================================================================
 * Decode phase 2: parse rep3 integer array into a value tree.
 * ========================================================================= */

static ipickl_val_t *decode_one_from_rep3(const rep3_buf_t *buf, size_t *pos);

/* Read opening guard + body as a sub-rep3_buf from rep3 integer stream. */
static rep3_buf_t *read_guarded_from_rep3(const rep3_buf_t *src, size_t *pos)
{
    if (*pos >= src->n) return NULL;

    bigint_t guard = {0, NULL};
    if (!bigint_copy(&guard, &src->ints[(*pos)++])) return NULL;

    bigint_t acc = {0, NULL};
    rep3_buf_t *body = (rep3_buf_t*)malloc(sizeof(rep3_buf_t));
    if (!body || !rep3_buf_init(body)) {
        free(body); bigint_free(&guard); return NULL;
    }

    while (*pos < src->n) {
        const bigint_t *x = &src->ints[*pos];

        if (bigint_cmp(x, &guard) == 0) {
            bigint_t check = {0, NULL};
            if (!bigint_copy(&check, &acc)) goto fail;
            if (!bigint_add_small(&check, 1)) { bigint_free(&check); goto fail; }
            int match = (bigint_cmp(&check, &guard) == 0);
            bigint_free(&check);
            if (match) { (*pos)++; break; }
        }

        bigint_t copy = {0, NULL};
        if (!bigint_copy(&copy, x)) goto fail;
        if (!bigint_add(&acc, x)) { bigint_free(&copy); goto fail; }
        if (!rep3_buf_push(body, &copy)) { bigint_free(&copy); goto fail; }
        (*pos)++;
    }

    bigint_free(&acc);
    bigint_free(&guard);
    return body;

fail:
    rep3_buf_free(body); free(body);
    bigint_free(&acc); bigint_free(&guard);
    return NULL;
}

static uint32_t bigint_to_u32(const bigint_t *v)
{
    if (!v || v->n == 0) return 0;
    uint32_t r = v->limb[0];
    if (v->n > 1) r |= ((uint32_t)v->limb[1] << 16);
    return r;
}

static ipickl_val_t *alloc_val(uint8_t tag)
{
    ipickl_val_t *v = (ipickl_val_t*)calloc(1, sizeof(ipickl_val_t));
    if (v) v->tag = tag;
    return v;
}

static ipickl_val_t *decode_str_from_rep3(rep3_buf_t *body)
{
    ipickl_val_t *val = alloc_val(IPICKL_TAG_STR);
    if (!val) return NULL;
    val->str.len = body->n;
    val->str.cp  = (uint32_t*)malloc(body->n * sizeof(uint32_t) + 1);
    if (!val->str.cp && body->n > 0) { free(val); return NULL; }
    for (size_t i = 0; i < body->n; i++)
        val->str.cp[i] = bigint_to_u32(&body->ints[i]);
    return val;
}

static ipickl_val_t *decode_seq_from_rep3(rep3_buf_t *body)
{
    ipickl_val_t *val = alloc_val(IPICKL_TAG_SEQ);
    if (!val) return NULL;

    size_t cap = 8, n = 0, pos = 0;
    ipickl_val_t **items = (ipickl_val_t**)malloc(cap * sizeof(ipickl_val_t*));
    if (!items) { free(val); return NULL; }

    while (pos < body->n) {
        if (n >= MAX_ITEMS) goto fail;
        ipickl_val_t *item = decode_one_from_rep3(body, &pos);
        if (!item) goto fail;
        if (n >= cap) {
            size_t nc = cap * 2;
            ipickl_val_t **p = (ipickl_val_t**)realloc(items, nc * sizeof(ipickl_val_t*));
            if (!p) { ipickl_free(item); goto fail; }
            items = p; cap = nc;
        }
        items[n++] = item;
    }

    val->seq.items = items;
    val->seq.len   = n;
    return val;

fail:
    for (size_t i = 0; i < n; i++) ipickl_free(items[i]);
    free(items); free(val);
    return NULL;
}

static ipickl_val_t *decode_dict_from_rep3(rep3_buf_t *body)
{
    ipickl_val_t *val = alloc_val(IPICKL_TAG_DICT);
    if (!val) return NULL;

    size_t cap = 8, n = 0, pos = 0;
    ipickl_val_t **keys = (ipickl_val_t**)malloc(cap * sizeof(ipickl_val_t*));
    ipickl_val_t **vals = (ipickl_val_t**)malloc(cap * sizeof(ipickl_val_t*));
    if (!keys || !vals) { free(keys); free(vals); free(val); return NULL; }

    while (pos < body->n) {
        if (n >= MAX_ITEMS) goto fail;
        ipickl_val_t *k = decode_one_from_rep3(body, &pos);
        if (!k) goto fail;
        ipickl_val_t *v = decode_one_from_rep3(body, &pos);
        if (!v) { ipickl_free(k); goto fail; }
        if (n >= cap) {
            size_t nc = cap * 2;
            ipickl_val_t **pk = (ipickl_val_t**)realloc(keys, nc * sizeof(ipickl_val_t*));
            ipickl_val_t **pv = (ipickl_val_t**)realloc(vals, nc * sizeof(ipickl_val_t*));
            if (!pk || !pv) {
                free(pk ? pk : keys); free(pv ? pv : vals);
                ipickl_free(k); ipickl_free(v); goto fail;
            }
            keys = pk; vals = pv; cap = nc;
        }
        keys[n] = k; vals[n] = v; n++;
    }

    val->dict.keys = keys;
    val->dict.vals = vals;
    val->dict.len  = n;
    return val;

fail:
    for (size_t i = 0; i < n; i++) { ipickl_free(keys[i]); ipickl_free(vals[i]); }
    free(keys); free(vals); free(val);
    return NULL;
}

static ipickl_val_t *decode_one_from_rep3(const rep3_buf_t *buf, size_t *pos)
{
    if (*pos >= buf->n) return NULL;
    uint32_t tag = bigint_to_u32(&buf->ints[(*pos)++]);

    switch (tag) {

        case IPICKL_TAG_NONE:
            return alloc_val(IPICKL_TAG_NONE);

        case IPICKL_TAG_POS_INT:
        case IPICKL_TAG_NEG_INT: {
            if (*pos >= buf->n) return NULL;
            ipickl_val_t *val = alloc_val((uint8_t)tag);
            if (!val) return NULL;
            if (!bigint_copy(&val->integer, &buf->ints[(*pos)++])) { free(val); return NULL; }
            return val;
        }

        case IPICKL_TAG_STR: {
            rep3_buf_t *body = read_guarded_from_rep3(buf, pos);
            if (!body) return NULL;
            ipickl_val_t *val = decode_str_from_rep3(body);
            rep3_buf_free(body); free(body);
            return val;
        }

        case IPICKL_TAG_SEQ: {
            rep3_buf_t *body = read_guarded_from_rep3(buf, pos);
            if (!body) return NULL;
            ipickl_val_t *val = decode_seq_from_rep3(body);
            rep3_buf_free(body); free(body);
            return val;
        }

        case IPICKL_TAG_DICT: {
            rep3_buf_t *body = read_guarded_from_rep3(buf, pos);
            if (!body) return NULL;
            ipickl_val_t *val = decode_dict_from_rep3(body);
            rep3_buf_free(body); free(body);
            return val;
        }

        case IPICKL_TAG_FRAC_POS:
        case IPICKL_TAG_FRAC_NEG: {
            if (*pos + 1 >= buf->n) return NULL;
            ipickl_val_t *val = alloc_val((uint8_t)tag);
            if (!val) return NULL;
            if (!bigint_copy(&val->frac.numer, &buf->ints[(*pos)++])) { free(val); return NULL; }
            if (!bigint_copy(&val->frac.denom, &buf->ints[(*pos)++])) {
                bigint_free(&val->frac.numer); free(val); return NULL;
            }
            return val;
        }

        default:
            return NULL;
    }
}

/* =========================================================================
 * Public: ipickl_decode
 *
 * Two-phase: first convert varint byte stream to rep3 integer array,
 * then parse rep3 into value tree.
 * ========================================================================= */

ipickl_val_t *ipickl_decode(const uint8_t *in, size_t len, size_t *consumed)
{
    if (consumed) *consumed = 0;
    if (!in || len == 0) return NULL;

    /* Phase 1: read all varints into a rep3 buffer.
     * Top-level has no guard, so we read as many integers as encode_value wrote.
     * We use the fact that the tag is always first to drive how many we read. */
    rep3_buf_t rep3;
    if (!rep3_buf_init(&rep3)) return NULL;

    size_t pos = 0, c;
    /* Read the whole byte stream as varints — decode_one_from_rep3 will consume
     * only what it needs from the rep3 buffer. */
    while (pos < len) {
        bigint_t v = {0, NULL};
        c = varint_read(in + pos, len - pos, &v);
        if (!c) break;
        pos += c;
        if (!rep3_buf_push(&rep3, &v)) { bigint_free(&v); break; }
    }

    /* Phase 2: parse one value from rep3 buffer */
    size_t rep3_pos = 0;
    ipickl_val_t *val = decode_one_from_rep3(&rep3, &rep3_pos);

    /* Compute bytes consumed: re-encode consumed rep3 ints back to byte count.
     * Simpler: we know pos consumed all bytes; for correct multi-value streams,
     * we need to count bytes for only rep3_pos integers. Re-scan: */
    size_t byte_consumed = 0;
    for (size_t i = 0; i < rep3_pos && i < rep3.n; i++) {
        uint8_t tmp[MAX_VARINT_BYTES];
        size_t n = varint_write(&rep3.ints[i], tmp, sizeof(tmp));
        byte_consumed += n;
    }

    rep3_buf_free(&rep3);
    if (consumed) *consumed = byte_consumed;
    return val;
}

/* =========================================================================
 * Public: ipickl_free
 * ========================================================================= */

void ipickl_free(ipickl_val_t *val)
{
    if (!val) return;
    switch (val->tag) {
        case IPICKL_TAG_POS_INT:
        case IPICKL_TAG_NEG_INT:
            bigint_free(&val->integer);
            break;
        case IPICKL_TAG_STR:
            free(val->str.cp);
            break;
        case IPICKL_TAG_SEQ:
            for (size_t i = 0; i < val->seq.len; i++) ipickl_free(val->seq.items[i]);
            free(val->seq.items);
            break;
        case IPICKL_TAG_DICT:
            for (size_t i = 0; i < val->dict.len; i++) {
                ipickl_free(val->dict.keys[i]);
                ipickl_free(val->dict.vals[i]);
            }
            free(val->dict.keys);
            free(val->dict.vals);
            break;
        case IPICKL_TAG_FRAC_POS:
        case IPICKL_TAG_FRAC_NEG:
            bigint_free(&val->frac.numer);
            bigint_free(&val->frac.denom);
            break;
        default:
            break;
    }
    free(val);
}

/* =========================================================================
 * Constructors
 * ========================================================================= */

ipickl_val_t *ipickl_new_none(void)
{
    return alloc_val(IPICKL_TAG_NONE);
}

ipickl_val_t *ipickl_new_uint(uint32_t v)
{
    ipickl_val_t *val = alloc_val(IPICKL_TAG_POS_INT);
    if (!val) return NULL;
    if (!bigint_from_u32(&val->integer, v)) { free(val); return NULL; }
    return val;
}

ipickl_val_t *ipickl_new_int32(int32_t v)
{
    uint8_t tag = (v >= 0) ? IPICKL_TAG_POS_INT : IPICKL_TAG_NEG_INT;
    ipickl_val_t *val = alloc_val(tag);
    if (!val) return NULL;
    uint32_t mag = (v >= 0) ? (uint32_t)v : (uint32_t)(-(int64_t)v);
    if (!bigint_from_u32(&val->integer, mag)) { free(val); return NULL; }
    return val;
}

ipickl_val_t *ipickl_new_bigint(const bigint_t *mag, int negative)
{
    uint8_t tag = negative ? IPICKL_TAG_NEG_INT : IPICKL_TAG_POS_INT;
    ipickl_val_t *val = alloc_val(tag);
    if (!val) return NULL;
    if (!bigint_copy(&val->integer, mag)) { free(val); return NULL; }
    return val;
}

ipickl_val_t *ipickl_new_str_cp(const uint32_t *cp, size_t len)
{
    ipickl_val_t *val = alloc_val(IPICKL_TAG_STR);
    if (!val) return NULL;
    val->str.cp = (uint32_t*)malloc((len + 1) * sizeof(uint32_t));
    if (!val->str.cp && len > 0) { free(val); return NULL; }
    if (len) memcpy(val->str.cp, cp, len * sizeof(uint32_t));
    val->str.len = len;
    return val;
}

ipickl_val_t *ipickl_new_str_utf8(const char *s)
{
    if (!s) s = "";
    /* Simple ASCII fast path — extend for full UTF-8 if needed */
    size_t len = strlen(s);
    uint32_t *cp = (uint32_t*)malloc((len + 1) * sizeof(uint32_t));
    if (!cp) return NULL;
    for (size_t i = 0; i < len; i++) cp[i] = (uint8_t)s[i];
    ipickl_val_t *val = ipickl_new_str_cp(cp, len);
    free(cp);
    return val;
}

ipickl_val_t *ipickl_new_seq(ipickl_val_t **items, size_t len)
{
    ipickl_val_t *val = alloc_val(IPICKL_TAG_SEQ);
    if (!val) return NULL;
    val->seq.items = items;
    val->seq.len   = len;
    return val;
}

ipickl_val_t *ipickl_new_dict(ipickl_val_t **keys, ipickl_val_t **vals, size_t len)
{
    ipickl_val_t *val = alloc_val(IPICKL_TAG_DICT);
    if (!val) return NULL;
    val->dict.keys = keys;
    val->dict.vals = vals;
    val->dict.len  = len;
    return val;
}

ipickl_val_t *ipickl_new_frac(const bigint_t *p, const bigint_t *q, int negative)
{
    uint8_t tag = negative ? IPICKL_TAG_FRAC_NEG : IPICKL_TAG_FRAC_POS;
    ipickl_val_t *val = alloc_val(tag);
    if (!val) return NULL;
    if (!bigint_copy(&val->frac.numer, p)) { free(val); return NULL; }
    if (!bigint_copy(&val->frac.denom, q)) {
        bigint_free(&val->frac.numer); free(val); return NULL;
    }
    return val;
}
