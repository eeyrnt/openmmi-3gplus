/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for cpl/airplay_der.
 *   argv[1] = path to a PKCS#7 (P7B) DER blob carrying one cert
 *   argv[2] = path to that same leaf certificate in DER
 * test.sh generates both with OpenSSL. We also test cp_ecdsa_der_to_raw with
 * hand-built DER signatures (no files needed).
 */
#include "airplay_der.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t slurp(const char *path, unsigned char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    assert(f);
    n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

static void test_p7b(const char *p7b_path, const char *cert_path)
{
    unsigned char p7b[16384], leaf[16384];
    const unsigned char *cert = NULL;
    size_t p7b_len, leaf_len, cert_len = 0;

    p7b_len = slurp(p7b_path, p7b, sizeof p7b);
    leaf_len = slurp(cert_path, leaf, sizeof leaf);
    assert(p7b_len > 0 && leaf_len > 0);

    assert(cp_p7b_single_certificate(p7b, p7b_len, &cert, &cert_len) == 0);
    assert(cert_len == leaf_len);
    assert(memcmp(cert, leaf, leaf_len) == 0);          /* exact leaf DER */
    assert(cert >= p7b && cert + cert_len <= p7b + p7b_len);  /* points into input */
    printf("  der p7b leaf extraction ok (%zu-byte cert)\n", cert_len);
}

static void test_ecdsa(void)
{
    unsigned char raw[64];
    unsigned i;

    /* SEQUENCE { INTEGER 1, INTEGER 2 } -> r=1 at [31], s=2 at [63] */
    static const unsigned char sig_small[] = {0x30,0x06, 0x02,0x01,0x01, 0x02,0x01,0x02};
    assert(cp_ecdsa_der_to_raw(sig_small, sizeof sig_small, raw) == 0);
    for (i = 0; i < 64; i++)
        assert(raw[i] == (i == 31 ? 1 : i == 63 ? 2 : 0));

    /* r with the high bit set is DER-encoded with a leading 0x00; that pad must
     * be stripped and the 32 value bytes left in place. r = 0x80 00..00 */
    {
        unsigned char sig_hi[8 + 33 + 3];
        size_t n = 0;
        unsigned char rint[35]; size_t rn = 0;
        rint[rn++] = 0x02; rint[rn++] = 33; rint[rn++] = 0x00; rint[rn++] = 0x80;
        for (i = 0; i < 31; i++) rint[rn++] = 0x00;
        sig_hi[n++] = 0x30; sig_hi[n++] = (unsigned char)(rn + 3);
        memcpy(sig_hi + n, rint, rn); n += rn;
        sig_hi[n++] = 0x02; sig_hi[n++] = 0x01; sig_hi[n++] = 0x02;
        assert(cp_ecdsa_der_to_raw(sig_hi, n, raw) == 0);
        assert(raw[0] == 0x80);
        for (i = 1; i < 32; i++) assert(raw[i] == 0);
        assert(raw[63] == 2);
    }

    /* a zero INTEGER must be rejected */
    {
        static const unsigned char sig_zero[] = {0x30,0x06, 0x02,0x01,0x00, 0x02,0x01,0x02};
        assert(cp_ecdsa_der_to_raw(sig_zero, sizeof sig_zero, raw) == -1);
    }
    printf("  der ecdsa->raw ok\n");
}

int main(int argc, char **argv)
{
    test_ecdsa();
    if (argc > 2)
        test_p7b(argv[1], argv[2]);
    else
        printf("  (p7b fixture not provided; skipped)\n");
    printf("cpl airplay_der self-test OK\n");
    return 0;
}
