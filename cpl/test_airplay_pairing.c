/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for cpl/airplay_pairing. The module is the ACCESSORY (the car);
 * this test plays the PHONE (controller) and drives both flows to completion:
 *
 *   - TLV8 round-trips, including a >255-byte value that must fragment.
 *   - pair-verify end to end: a Monocypher controller (X25519 + Ed25519) runs
 *     M1/M3 against the accessory, and the derived Control keys must mirror.
 *   - pair-setup end to end: a full SRP6a client (OpenSSL BN) runs M1/M3/M5,
 *     checks the server proof, and the accessory must save the controller.
 *
 * argv[1] is the libcrypto path the accessory dlopen's for its SRP BN_* (the
 * on-car code uses the MMI crypto lib); the test itself links OpenSSL for its
 * own client-side bignum. No real identity or Apple material is used.
 */
#include "airplay_pairing.h"
#include "vendor/monocypher/monocypher-ed25519.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <openssl/bn.h>
#include <openssl/rand.h>

/* ---- helpers mirroring the module's AEAD / HKDF ------------------------ */

static void t_hkdf(unsigned char k[32], const unsigned char *sh, size_t shn,
                   const char *salt, const char *info)
{ crypto_sha512_hkdf(k, 32, sh, shn, (const unsigned char *)salt, strlen(salt),
                     (const unsigned char *)info, strlen(info)); }

static void t_seal(const unsigned char key[32], const char *label,
                   const unsigned char *in, size_t n, unsigned char *out)
{
    crypto_aead_ctx c;
    unsigned char nonce[12] = {0};
    memcpy(nonce + 4, label, 8);
    crypto_aead_init_ietf(&c, key, nonce);
    crypto_aead_write(&c, out, out + n, NULL, 0, in, n);
    crypto_wipe(&c, sizeof c);
}

static int t_open(const unsigned char key[32], const char *label,
                  const unsigned char *in, size_t n, unsigned char *out)
{
    crypto_aead_ctx c;
    unsigned char nonce[12] = {0};
    int rc;
    if (n < 16) return -1;
    memcpy(nonce + 4, label, 8);
    crypto_aead_init_ietf(&c, key, nonce);
    rc = crypto_aead_read(&c, out, in + n - 16, NULL, 0, in, n - 16);
    crypto_wipe(&c, sizeof c);
    return rc;
}

/* ---- store (shared by both flows) -------------------------------------- */

static struct {
    int has;
    unsigned char id[128];
    size_t id_len;
    unsigned char pub[32];
} g_reg;

static int store_lookup(void *c, const unsigned char *id, size_t n, unsigned char pub[32])
{
    (void)c;
    if (g_reg.has && n == g_reg.id_len && memcmp(id, g_reg.id, n) == 0) {
        memcpy(pub, g_reg.pub, 32);
        return 0;
    }
    return -1;
}

static int store_save(void *c, const unsigned char *id, size_t n, const unsigned char pub[32])
{
    (void)c;
    if (n > sizeof g_reg.id) return -1;
    memcpy(g_reg.id, id, n);
    g_reg.id_len = n;
    memcpy(g_reg.pub, pub, 32);
    g_reg.has = 1;
    return 0;
}

/* ====================================================================== */

static void test_tlv8(void)
{
    unsigned char buf[1024], big[300], out[512];
    size_t used = 0, n = 0;
    unsigned i;
    unsigned char one = 1;
    for (i = 0; i < sizeof big; i++) big[i] = (unsigned char)i;

    assert(cp_tlv8_append(buf, sizeof buf, &used, 6, &one, 1) == 0);
    assert(cp_tlv8_append(buf, sizeof buf, &used, 3, big, sizeof big) == 0);
    /* type 3 fragments: 255 + 45, i.e. two records -> 4 header bytes */
    assert(used == (2 + 1) + (2 + 255 + 2 + 45));

    assert(cp_tlv8_get(buf, used, 3, out, sizeof out, &n) == 0 && n == sizeof big);
    assert(memcmp(out, big, sizeof big) == 0);
    assert(cp_tlv8_get(buf, used, 6, out, sizeof out, &n) == 0 && n == 1 && out[0] == 1);
    assert(cp_tlv8_get(buf, used, 9, out, sizeof out, &n) == 1);  /* absent */
    printf("  tlv8 ok\n");
}

/* ---- pair-verify: Monocypher controller -------------------------------- */

static void test_pair_verify(const char *lib)
{
    struct cp_pairing_store store = { NULL, store_lookup, store_save };
    struct cp_pairing *acc;
    unsigned char acc_seed[32], acc_ltpk[32], acc_ltsk[64], seedcopy[32];
    unsigned char ph_seed[32], ph_ltpk[32], ph_ltsk[64];
    unsigned char ph_x_priv[32], ph_x_pub[32], shared[32], enc[32];
    unsigned char m1[128], out[1024], sub[512], sub3[256], sealed3[512], m3[700];
    unsigned char acc_x[32], sealed2[512], acc_id[128], acc_sig[64], sd[256], psig[64], psd[256];
    unsigned char rk[32], wk[32], acc_rk[32], acc_wk[32];
    size_t used, outn = 0, got = 0, s2n = 0, acc_idn = 0, sub3n = 0, z = 0;
    unsigned i;
    unsigned char st;
    static const unsigned char ph_id[8] = {'P','H','O','N','E','I','D','1'};

    for (i = 0; i < 32; i++) { acc_seed[i] = (unsigned char)(i + 1); ph_seed[i] = (unsigned char)(i + 100); }
    memcpy(seedcopy, acc_seed, 32);
    crypto_ed25519_key_pair(acc_ltsk, acc_ltpk, seedcopy);   /* accessory long-term id */
    memcpy(seedcopy, ph_seed, 32);
    crypto_ed25519_key_pair(ph_ltsk, ph_ltpk, seedcopy);     /* phone long-term id */

    /* register the phone as a known controller (pair-setup would have done this) */
    memset(&g_reg, 0, sizeof g_reg);
    memcpy(g_reg.id, ph_id, 8); g_reg.id_len = 8; memcpy(g_reg.pub, ph_ltpk, 32); g_reg.has = 1;

    acc = cp_pairing_create(CP_PAIR_VERIFY, acc_seed, (const unsigned char *)"ACCID", 5, &store, lib, 1000);
    assert(acc);

    /* M1: phone ephemeral X25519 pub */
    RAND_bytes(ph_x_priv, 32);
    crypto_x25519_public_key(ph_x_pub, ph_x_priv);
    used = 0; st = 1;
    assert(cp_tlv8_append(m1, sizeof m1, &used, 6, &st, 1) == 0);
    assert(cp_tlv8_append(m1, sizeof m1, &used, 3, ph_x_pub, 32) == 0);
    assert(cp_pairing_handle(acc, m1, used, out, sizeof out, &outn, 1001) == 0);

    /* M2: next=2, accessory X25519 pub, sealed{id,sig} */
    assert(cp_tlv8_get(out, outn, 6, &st, 1, &got) == 0 && st == 2);
    assert(cp_tlv8_get(out, outn, 3, acc_x, 32, &got) == 0 && got == 32);
    assert(cp_tlv8_get(out, outn, 5, sealed2, sizeof sealed2, &s2n) == 0 && s2n >= 16);

    crypto_x25519(shared, ph_x_priv, acc_x);
    t_hkdf(enc, shared, 32, "Pair-Verify-Encrypt-Salt", "Pair-Verify-Encrypt-Info");
    assert(t_open(enc, "PV-Msg02", sealed2, s2n, sub) == 0);
    assert(cp_tlv8_get(sub, s2n - 16, 1, acc_id, sizeof acc_id, &acc_idn) == 0 && acc_idn == 5);
    assert(cp_tlv8_get(sub, s2n - 16, 10, acc_sig, 64, &z) == 0 && z == 64);
    /* the accessory signed own || id || peer with its long-term key */
    memcpy(sd, acc_x, 32); memcpy(sd + 32, acc_id, acc_idn); memcpy(sd + 32 + acc_idn, ph_x_pub, 32);
    assert(crypto_ed25519_check(acc_sig, acc_ltpk, sd, 64 + acc_idn) == 0);

    /* M3: phone signs peer(ph_x) || id || own(acc_x), sealed */
    memcpy(psd, ph_x_pub, 32); memcpy(psd + 32, ph_id, 8); memcpy(psd + 40, acc_x, 32);
    crypto_ed25519_sign(psig, ph_ltsk, psd, 64 + 8);
    assert(cp_tlv8_append(sub3, sizeof sub3, &sub3n, 1, ph_id, 8) == 0);
    assert(cp_tlv8_append(sub3, sizeof sub3, &sub3n, 10, psig, 64) == 0);
    t_seal(enc, "PV-Msg03", sub3, sub3n, sealed3);
    used = 0; st = 3;
    assert(cp_tlv8_append(m3, sizeof m3, &used, 6, &st, 1) == 0);
    assert(cp_tlv8_append(m3, sizeof m3, &used, 5, sealed3, sub3n + 16) == 0);
    outn = 0;
    assert(cp_pairing_handle(acc, m3, used, out, sizeof out, &outn, 1002) == 0);
    assert(cp_tlv8_get(out, outn, 6, &st, 1, &got) == 0 && st == 4);
    assert(cp_pairing_complete(acc));

    /* Control keys mirror: accessory read == what the phone would write, etc. */
    assert(cp_pairing_keys(acc, rk, wk) == 0);
    t_hkdf(acc_rk, shared, 32, "Control-Salt", "Control-Write-Encryption-Key");
    t_hkdf(acc_wk, shared, 32, "Control-Salt", "Control-Read-Encryption-Key");
    assert(memcmp(rk, acc_rk, 32) == 0 && memcmp(wk, acc_wk, 32) == 0);

    cp_pairing_destroy(acc);
    printf("  pair-verify ok\n");
}

/* ---- pair-setup: SRP6a client over OpenSSL BN -------------------------- */

static const char SRP_PRIME[] =
    "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74"
    "020BBEA63B139B22514A08798E3404DDEF9519B3CD3A431B302B0A6DF25F1437"
    "4FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
    "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF05"
    "98DA48361C55D39A69163FA8FD24CF5F83655D23DCA3AD961C62F356208552BB"
    "9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B"
    "E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF6955817183"
    "995497CEA956AE515D2261898FA051015728E5A8AAAC42DAD33170D04507A33A"
    "85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7DB3970F85A6E1E4C7AB"
    "F5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864D8"
    "7602733EC86A64521F2B18177B200CBBE117577A615D6C770988C0BAD946E208"
    "E24FA074E5AB3143DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF";

static void sha512_3(unsigned char out[64], const unsigned char *a, size_t an,
                     const unsigned char *b, size_t bn, const unsigned char *c, size_t cn)
{
    crypto_sha512_ctx h;
    crypto_sha512_init(&h);
    if (an) crypto_sha512_update(&h, a, an);
    if (bn) crypto_sha512_update(&h, b, bn);
    if (cn) crypto_sha512_update(&h, c, cn);
    crypto_sha512_final(&h, out);
}

static void test_pair_setup(const char *lib)
{
    struct cp_pairing_store store = { NULL, store_lookup, store_save };
    struct cp_pairing *acc;
    unsigned char acc_seed[32];
    unsigned char m[800], out[1024];
    unsigned char B[384], salt[16], Abytes[384], Nb[384], Gb[384], Sbytes[384];
    unsigned char dg[64], cred[64], shared[64], hN[64], hG[64], hPS[64], pf[64], sproof[64], chk[64];
    unsigned char enc[32], ck[32], ak[32], sd[256];
    unsigned char ph_seed[32], ph_ltpk[32], ph_ltsk[64], seedcopy[32];
    unsigned char sub[256], sealed[512], sub6[512], acc_id[128], acc_pub[32], acc_sig[64];
    size_t used, outn = 0, got = 0, s6n = 0, acc_idn = 0, z = 0, subn = 0;
    unsigned i;
    unsigned char st, five = 5;
    int Sn;
    static const unsigned char ph_id[8] = {'S','E','T','U','P','I','D','1'};
    BN_CTX *ctx = BN_CTX_new();
    BIGNUM *N = NULL, *g = BN_new(), *x = BN_new(), *a = BN_new(), *A = BN_new();
    BIGNUM *k = BN_new(), *u = BN_new(), *v = BN_new(), *base = BN_new();
    BIGNUM *expo = BN_new(), *S = BN_new(), *Bn = BN_new(), *t = BN_new();
    unsigned char abytes[32];

    memset(&g_reg, 0, sizeof g_reg);
    for (i = 0; i < 32; i++) { acc_seed[i] = (unsigned char)(i + 7); ph_seed[i] = (unsigned char)(i + 200); }
    memcpy(seedcopy, ph_seed, 32);
    crypto_ed25519_key_pair(ph_ltsk, ph_ltpk, seedcopy);

    acc = cp_pairing_create(CP_PAIR_SETUP, acc_seed, (const unsigned char *)"ACCSETUP", 8, &store, lib, 2000);
    assert(acc);

    /* M1 -> accessory returns B, salt */
    used = 0; st = 1;
    assert(cp_tlv8_append(m, sizeof m, &used, 6, &st, 1) == 0);
    assert(cp_pairing_handle(acc, m, used, out, sizeof out, &outn, 2001) == 0);
    assert(cp_tlv8_get(out, outn, 6, &st, 1, &got) == 0 && st == 2);
    assert(cp_tlv8_get(out, outn, 3, B, 384, &got) == 0 && got == 384);
    assert(cp_tlv8_get(out, outn, 2, salt, 16, &got) == 0 && got == 16);

    /* SRP6a client */
    assert(BN_hex2bn(&N, SRP_PRIME) > 0);
    BN_set_word(g, 5);
    BN_bn2binpad(N, Nb, 384);
    BN_bn2binpad(g, Gb, 384);
    /* x = SHA512(salt || SHA512("Pair-Setup:3939")) */
    crypto_sha512(cred, (const unsigned char *)"Pair-Setup:3939", 15);
    sha512_3(dg, salt, 16, cred, 64, NULL, 0);
    BN_bin2bn(dg, 64, x);
    /* a random, A = g^a mod N */
    RAND_bytes(abytes, 32);
    BN_bin2bn(abytes, 32, a);
    BN_mod_exp(A, g, a, N, ctx);
    BN_bn2binpad(A, Abytes, 384);
    /* k = SHA512(N || PAD(g)); u = SHA512(A || B) */
    sha512_3(dg, Nb, 384, Gb, 384, NULL, 0); BN_bin2bn(dg, 64, k);
    sha512_3(dg, Abytes, 384, B, 384, NULL, 0); BN_bin2bn(dg, 64, u);
    /* v = g^x; base = (B - k*v) mod N; S = base^(a + u*x) mod N */
    BN_mod_exp(v, g, x, N, ctx);
    BN_mod_mul(t, k, v, N, ctx);
    BN_bin2bn(B, 384, Bn);
    BN_mod_sub(base, Bn, t, N, ctx);
    BN_mul(t, u, x, ctx);
    BN_add(expo, a, t);
    BN_mod_exp(S, base, expo, N, ctx);
    Sn = BN_bn2bin(S, Sbytes);                 /* minimal bytes, as the accessory hashes */
    assert(Sn > 0 && Sn <= 384);
    crypto_sha512(shared, Sbytes, (size_t)Sn);
    /* M1 proof = SHA512( (SHA512(N) xor SHA512(g=0x05)) || SHA512("Pair-Setup") || salt || A || B || K ) */
    crypto_sha512(hN, Nb, 384);
    crypto_sha512(hG, &five, 1);
    for (i = 0; i < 64; i++) hN[i] ^= hG[i];
    crypto_sha512(hPS, (const unsigned char *)"Pair-Setup", 10);
    {
        crypto_sha512_ctx h;
        crypto_sha512_init(&h);
        crypto_sha512_update(&h, hN, 64);
        crypto_sha512_update(&h, hPS, 64);
        crypto_sha512_update(&h, salt, 16);
        crypto_sha512_update(&h, Abytes, 384);
        crypto_sha512_update(&h, B, 384);
        crypto_sha512_update(&h, shared, 64);
        crypto_sha512_final(&h, pf);
    }

    /* M3 -> accessory returns its server proof */
    used = 0; st = 3;
    assert(cp_tlv8_append(m, sizeof m, &used, 6, &st, 1) == 0);
    assert(cp_tlv8_append(m, sizeof m, &used, 3, Abytes, 384) == 0);
    assert(cp_tlv8_append(m, sizeof m, &used, 4, pf, 64) == 0);
    outn = 0;
    assert(cp_pairing_handle(acc, m, used, out, sizeof out, &outn, 2002) == 0);
    assert(cp_tlv8_get(out, outn, 6, &st, 1, &got) == 0 && st == 4);
    assert(cp_tlv8_get(out, outn, 4, sproof, 64, &got) == 0 && got == 64);
    sha512_3(chk, Abytes, 384, pf, 64, shared, 64);
    assert(memcmp(chk, sproof, 64) == 0);       /* server proof verifies */

    /* M5: exchange identities under the Pair-Setup-Encrypt key */
    t_hkdf(enc, shared, 64, "Pair-Setup-Encrypt-Salt", "Pair-Setup-Encrypt-Info");
    t_hkdf(ck, shared, 64, "Pair-Setup-Controller-Sign-Salt", "Pair-Setup-Controller-Sign-Info");
    memcpy(sd, ck, 32); memcpy(sd + 32, ph_id, 8); memcpy(sd + 40, ph_ltpk, 32);
    {
        unsigned char psig[64];
        crypto_ed25519_sign(psig, ph_ltsk, sd, 64 + 8);
        assert(cp_tlv8_append(sub, sizeof sub, &subn, 1, ph_id, 8) == 0);
        assert(cp_tlv8_append(sub, sizeof sub, &subn, 3, ph_ltpk, 32) == 0);
        assert(cp_tlv8_append(sub, sizeof sub, &subn, 10, psig, 64) == 0);
    }
    t_seal(enc, "PS-Msg05", sub, subn, sealed);
    used = 0; st = 5;
    assert(cp_tlv8_append(m, sizeof m, &used, 6, &st, 1) == 0);
    assert(cp_tlv8_append(m, sizeof m, &used, 5, sealed, subn + 16) == 0);
    outn = 0;
    assert(cp_pairing_handle(acc, m, used, out, sizeof out, &outn, 2003) == 0);

    /* M6: accessory identity, and the controller must be saved */
    assert(cp_tlv8_get(out, outn, 6, &st, 1, &got) == 0 && st == 6);
    assert(cp_tlv8_get(out, outn, 5, sub6, sizeof sub6, &s6n) == 0 && s6n >= 16);
    {
        unsigned char plain[512];
        assert(t_open(enc, "PS-Msg06", sub6, s6n, plain) == 0);
        assert(cp_tlv8_get(plain, s6n - 16, 1, acc_id, sizeof acc_id, &acc_idn) == 0);
        assert(cp_tlv8_get(plain, s6n - 16, 3, acc_pub, 32, &z) == 0 && z == 32);
        assert(cp_tlv8_get(plain, s6n - 16, 10, acc_sig, 64, &z) == 0 && z == 64);
        t_hkdf(ak, shared, 64, "Pair-Setup-Accessory-Sign-Salt", "Pair-Setup-Accessory-Sign-Info");
        memcpy(sd, ak, 32); memcpy(sd + 32, acc_id, acc_idn); memcpy(sd + 32 + acc_idn, acc_pub, 32);
        assert(crypto_ed25519_check(acc_sig, acc_pub, sd, 64 + acc_idn) == 0);
    }
    assert(cp_pairing_complete(acc));
    assert(g_reg.has && g_reg.id_len == 8 && memcmp(g_reg.id, ph_id, 8) == 0 &&
           memcmp(g_reg.pub, ph_ltpk, 32) == 0);

    BN_free(N); BN_free(g); BN_free(x); BN_free(a); BN_free(A); BN_free(k);
    BN_free(u); BN_free(v); BN_free(base); BN_free(expo); BN_free(S); BN_free(Bn); BN_free(t);
    BN_CTX_free(ctx);
    cp_pairing_destroy(acc);
    printf("  pair-setup (SRP6a) ok\n");
}

int main(int argc, char **argv)
{
    const char *lib = argc > 1 ? argv[1] : NULL;
    test_tlv8();
    test_pair_verify(lib);
    test_pair_setup(lib);
    printf("cpl airplay_pairing self-test OK\n");
    return 0;
}
