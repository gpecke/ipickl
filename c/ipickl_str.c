/* ipickl_str.c — human-readable string representation of ipickl values.
 *
 * Mirrors Python gb3.py vtostr()/vs() conventions:
 *   None        → *None*
 *   integers    → 0x... (hex, signed: -0x...)
 *   strings     → "quoted", ASCII printable, \uXXXX for others
 *   sequences   → [a,b,c]
 *   dicts       → {key=val,key=val}
 *   fractions   → Frac(p,q) or Frac(-p,q)
 *
 * Build alongside ipickl.c:
 *   gcc ... ipickl.c ipickl_str.c bigint.c
 *
 * ipickl project — MIT Licence — G. Eckersley
 */

#include "ipickl.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

/* =========================================================================
 * Internal write cursor
 * ========================================================================= */

typedef struct {
    char  *buf;
    size_t pos;
    size_t cap;   /* total buffer size including null terminator */
} sbuf_t;

/* All sb_* helpers return 1 on success, 0 if buffer full.
 * Buffer is always null-terminated after each write. */

static int sb_raw(sbuf_t *b, const char *s, size_t n)
{
    if (b->pos + n >= b->cap) return 0;  /* leave room for '\0' */
    memcpy(b->buf + b->pos, s, n);
    b->pos += n;
    b->buf[b->pos] = '\0';
    return 1;
}

static int sb_str(sbuf_t *b, const char *s)
{
    return sb_raw(b, s, strlen(s));
}

static int sb_char(sbuf_t *b, char c)
{
    return sb_raw(b, &c, 1);
}

static int sb_fmt(sbuf_t *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b->buf + b->pos, b->cap - b->pos, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= b->cap - b->pos) return 0;
    b->pos += (size_t)n;
    return 1;
}

/* =========================================================================
 * Bigint → hex string (no prefix)
 * ========================================================================= */

static int bigint_to_hex(sbuf_t *b, const bigint_t *v)
{
    if (!v || v->n == 0) return sb_char(b, '0');

    uint16_t n = v->n;
    while (n > 0 && v->limb[n - 1] == 0) n--;
    if (n == 0) return sb_char(b, '0');

    /* Highest limb without leading zeros, rest with 4 digits */
    for (uint16_t i = n; i-- > 0; ) {
        if (i == n - 1)
            { if (!sb_fmt(b, "%x",   v->limb[i])) return 0; }
        else
            { if (!sb_fmt(b, "%04x", v->limb[i])) return 0; }
    }
    return 1;
}

/* =========================================================================
 * Recursive value → string
 * ========================================================================= */

static int val_to_str(sbuf_t *b, const ipickl_val_t *val);

static int integer_to_str(sbuf_t *b, const ipickl_val_t *val)
{
    int neg = (val->tag == IPICKL_TAG_NEG_INT);
    if (neg && !sb_char(b, '-'))   return 0;
    if (!sb_str(b, "0x"))          return 0;
    return bigint_to_hex(b, &val->integer);
}

static int str_to_str(sbuf_t *b, const ipickl_val_t *val)
{
    if (!sb_char(b, '"')) return 0;
    for (size_t i = 0; i < val->str.len; i++) {
        uint32_t cp = val->str.cp[i];
        if (cp >= 0x20 && cp < 0x7F) {
            /* Printable ASCII — escape backslash and double-quote */
            if (cp == '"'  && !sb_str(b, "\\\"")) return 0;
            else if (cp == '\\' && !sb_str(b, "\\\\")) return 0;
            else if (!sb_char(b, (char)cp)) return 0;
        } else if (cp <= 0xFFFF) {
            if (!sb_fmt(b, "\\u%04x", cp)) return 0;
        } else {
            if (!sb_fmt(b, "\\U%08x", cp)) return 0;
        }
    }
    return sb_char(b, '"');
}

static int seq_to_str(sbuf_t *b, const ipickl_val_t *val)
{
    if (!sb_char(b, '[')) return 0;
    for (size_t i = 0; i < val->seq.len; i++) {
        if (i > 0 && !sb_char(b, ',')) return 0;
        if (!val_to_str(b, val->seq.items[i])) return 0;
    }
    return sb_char(b, ']');
}

static int dict_to_str(sbuf_t *b, const ipickl_val_t *val)
{
    if (!sb_char(b, '{')) return 0;
    for (size_t i = 0; i < val->dict.len; i++) {
        if (i > 0 && !sb_char(b, ',')) return 0;
        if (!val_to_str(b, val->dict.keys[i])) return 0;
        if (!sb_char(b, '='))                  return 0;
        if (!val_to_str(b, val->dict.vals[i])) return 0;
    }
    return sb_char(b, '}');
}

static int frac_to_str(sbuf_t *b, const ipickl_val_t *val)
{
    int neg = (val->tag == IPICKL_TAG_FRAC_NEG);
    if (!sb_str(b, neg ? "Frac(-0x" : "Frac(0x")) return 0;
    if (!bigint_to_hex(b, &val->frac.numer))       return 0;
    if (!sb_str(b, ",0x"))                          return 0;
    if (!bigint_to_hex(b, &val->frac.denom))       return 0;
    return sb_char(b, ')');
}

static int val_to_str(sbuf_t *b, const ipickl_val_t *val)
{
    if (!val) return sb_str(b, "*None*");
    switch (val->tag) {
        case IPICKL_TAG_NONE:     return sb_str(b, "*None*");
        case IPICKL_TAG_POS_INT:
        case IPICKL_TAG_NEG_INT:  return integer_to_str(b, val);
        case IPICKL_TAG_STR:      return str_to_str(b, val);
        case IPICKL_TAG_SEQ:      return seq_to_str(b, val);
        case IPICKL_TAG_DICT:     return dict_to_str(b, val);
        case IPICKL_TAG_FRAC_POS:
        case IPICKL_TAG_FRAC_NEG: return frac_to_str(b, val);
        default:                  return sb_fmt(b, "?tag%u?", val->tag);
    }
}

/* =========================================================================
 * Public API
 * ========================================================================= */

size_t ipickl_to_str(const ipickl_val_t *val, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (cap == 1) return 0;

    sbuf_t b = { out, 0, cap };
    if (!val_to_str(&b, val)) return 0;
    return b.pos;
}
