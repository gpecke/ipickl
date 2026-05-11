/* test_crosscheck_c.c — C helper for test_crosscheck.py
 *
 * Modes:
 *   ./test_crosscheck_c roundtrip
 *     Reads hex bytes on stdin, decodes with ipickl_decode,
 *     re-encodes with ipickl_encode, prints hex on stdout.
 *
 * Build:
 *   gcc -Wall -Wextra -o test_crosscheck_c test_crosscheck_c.c ipickl.c bigint.c
 *
 * ipickl project — MIT Licence — G. Eckersley
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "ipickl.h"

#define MAX_BUF 65536

static int read_hex(const char *hex, uint8_t *out, size_t *len)
{
    size_t hlen = strlen(hex);
    if (hlen % 2 != 0) return 0;
    *len = hlen / 2;
    if (*len > MAX_BUF) return 0;
    for (size_t i = 0; i < *len; i++) {
        unsigned byte;
        if (sscanf(hex + i*2, "%02x", &byte) != 1) return 0;
        out[i] = (uint8_t)byte;
    }
    return 1;
}

static void print_hex(const uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; i++) printf("%02x", buf[i]);
    printf("\n");
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s roundtrip\n", argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "roundtrip") == 0) {
        /* Read hex from stdin */
        char hex[MAX_BUF * 2 + 2];
        if (!fgets(hex, sizeof(hex), stdin)) {
            fprintf(stderr, "read error\n");
            return 1;
        }
        /* Trim newline */
        hex[strcspn(hex, "\r\n")] = '\0';

        static uint8_t in_buf[MAX_BUF];
        static uint8_t out_buf[MAX_BUF];
        size_t in_len = 0;

        if (!read_hex(hex, in_buf, &in_len)) {
            fprintf(stderr, "hex parse error\n");
            return 1;
        }

        /* Decode */
        size_t consumed = 0;
        ipickl_val_t *val = ipickl_decode(in_buf, in_len, &consumed);
        if (!val) {
            fprintf(stderr, "decode failed\n");
            return 1;
        }
        if (consumed != in_len) {
            fprintf(stderr, "decode consumed %zu of %zu bytes\n", consumed, in_len);
            ipickl_free(val);
            return 1;
        }

        /* Re-encode */
        size_t out_len = ipickl_encode(val, out_buf, sizeof(out_buf));
        ipickl_free(val);

        if (!out_len) {
            fprintf(stderr, "encode failed\n");
            return 1;
        }

        print_hex(out_buf, out_len);
        return 0;
    }

    fprintf(stderr, "unknown mode: %s\n", argv[1]);
    return 1;
}
