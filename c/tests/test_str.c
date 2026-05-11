/* test_str.c — smoke test for ipickl_str.c
 *
 * Used by run_tests.sh to verify ipickl_to_str() output.
 *
 * Build:
 *   gcc -Wall -Wextra -o test_str test_str.c ipickl.c ipickl_str.c bigint.c
 *
 * ipickl project — MIT Licence — G. Eckersley
 */

#include <stdio.h>
#include <stdlib.h>
#include "ipickl.h"

static void show(const char *label, ipickl_val_t *v)
{
    char buf[256];
    ipickl_to_str(v, buf, sizeof(buf));
    printf("%-20s → %s\n", label, buf);
    ipickl_free(v);
}

int main(void)
{
    printf("ipickl_to_str smoke test\n");
    printf("========================\n");

    show("None",        ipickl_new_none());
    show("0",           ipickl_new_uint(0));
    show("255",         ipickl_new_uint(255));
    show("-42",         ipickl_new_int32(-42));
    show("0xDEADBEEF",  ipickl_new_uint(0xDEADBEEFu));
    show("\"hello\"",   ipickl_new_str_utf8("hello world"));

    /* Unicode codepoints */
    uint32_t cp[] = { 0x68, 0xE9, 0x1D11E };
    show("hé𝄞",        ipickl_new_str_cp(cp, 3));

    /* Sequence */
    ipickl_val_t **items = malloc(3 * sizeof(ipickl_val_t*));
    items[0] = ipickl_new_uint(1);
    items[1] = ipickl_new_str_utf8("two");
    items[2] = ipickl_new_none();
    show("[1,two,None]", ipickl_new_seq(items, 3));

    /* Dict */
    ipickl_val_t **keys = malloc(2 * sizeof(ipickl_val_t*));
    ipickl_val_t **vals = malloc(2 * sizeof(ipickl_val_t*));
    keys[0] = ipickl_new_str_utf8("cmd");
    vals[0] = ipickl_new_str_utf8("shift_dr");
    keys[1] = ipickl_new_str_utf8("bits");
    vals[1] = ipickl_new_uint(32);
    show("{cmd,bits}",   ipickl_new_dict(keys, vals, 2));

    /* Fraction */
    bigint_t p = {0,NULL}, q = {0,NULL};
    bigint_from_u32(&p, 1);
    bigint_from_u32(&q, 3);
    show("Frac(1/3)",    ipickl_new_frac(&p, &q, 0));
    bigint_free(&p); bigint_free(&q);

    return 0;
}
