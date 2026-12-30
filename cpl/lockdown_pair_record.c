/* SPDX-License-Identifier: GPL-3.0-only
 * See lockdown_pair_record.h. Port of r8_pair.h r8_generate() (DiPlay lineage,
 * GPL-3.0) to direct OpenSSL. Classic RSA/X509 APIs are used to match the proven
 * on-car construction byte for byte; compiled with -Wno-deprecated-declarations.
 */
#include "lockdown_pair_record.h"

#include <string.h>
#include <stdio.h>

#include <openssl/bio.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <openssl/bn.h>
#include <openssl/rand.h>
#include <openssl/objects.h>

static void erase(void *p, size_t n)
{ volatile unsigned char *q = p; while (n--) *q++ = 0; }

/* RFC 4122 v4 UUID, uppercase, into id[37]. */
static int gen_uuid(char id[37])
{
    static const char *hex = "0123456789ABCDEF";
    unsigned char r[16];
    unsigned i, j = 0;
    if (RAND_bytes(r, 16) != 1) return -1;
    r[6] = (unsigned char)((r[6] & 0x0f) | 0x40);
    r[8] = (unsigned char)((r[8] & 0x3f) | 0x80);
    for (i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) id[j++] = '-';
        id[j++] = hex[r[i] >> 4];
        id[j++] = hex[r[i] & 15];
    }
    id[j] = 0;
    return 0;
}

static int add_ext(X509 *cert, const char *key, const char *value)
{
    X509_EXTENSION *ext = X509V3_EXT_conf_nid(NULL, NULL, OBJ_txt2nid(key),
                                              (char *)value);
    int ok;
    if (!ext) return -1;
    ok = X509_add_ext(cert, ext, -1);
    X509_EXTENSION_free(ext);
    return ok == 1 ? 0 : -1;
}

/* PEM-encode object (cert or private key) into dest/len. */
static int pem_blob(int is_key, void *object, char *dest, size_t cap, size_t *len)
{
    BIO *bio = BIO_new(BIO_s_mem());
    int ok, n, rc = -1;
    if (!bio) return -1;
    ok = is_key ? PEM_write_bio_PrivateKey(bio, (EVP_PKEY *)object, NULL, NULL,
                                           0, NULL, NULL)
                : PEM_write_bio_X509(bio, (X509 *)object);
    if (ok == 1) {
        n = BIO_read(bio, dest, (int)cap - 1);
        if (n > 0 && (size_t)n < cap) { dest[n] = 0; *len = (size_t)n; rc = 0; }
    }
    BIO_free(bio);
    return rc;
}

void lockdown_pair_record_clear(lockdown_pair_record *r)
{ if (r) erase(r, sizeof(*r)); }

int lockdown_pair_record_generate(const char *device_pubkey_pem, size_t pem_len,
                                  const char *system_buid, lockdown_pair_record *out)
{
    BIO *bio = NULL;
    BIGNUM *e = NULL;
    RSA *rsa[3] = {NULL, NULL, NULL};   /* [0] root, [1] host, [2] device(pub) */
    EVP_PKEY *key[3] = {NULL, NULL, NULL};
    X509 *cert = NULL;
    unsigned char digest[64];
    char ski[41];
    unsigned i, j, dlen = 0;
    int rc = LOCKDOWN_PAIR_CRYPTO;
    struct { char *buf; size_t *len; } slot[3];

    if (!device_pubkey_pem || pem_len < 128 || pem_len > 16384 || !system_buid ||
        strlen(system_buid) != 36 || !out ||
        memcmp(device_pubkey_pem, "-----BEGIN RSA PUBLIC KEY-----", 30) != 0)
        return LOCKDOWN_PAIR_ARG;

    memset(out, 0, sizeof(*out));
    slot[0].buf = out->root_cert;   slot[0].len = &out->root_cert_len;
    slot[1].buf = out->host_cert;   slot[1].len = &out->host_cert_len;
    slot[2].buf = out->device_cert; slot[2].len = &out->device_cert_len;

    bio = BIO_new_mem_buf(device_pubkey_pem, (int)pem_len);
    if (!bio) goto done;
    rsa[2] = PEM_read_bio_RSAPublicKey(bio, NULL, NULL, NULL);
    if (!rsa[2] || RSA_bits(rsa[2]) < 2048 || RSA_bits(rsa[2]) > 8192) goto done;

    e = BN_new();
    if (!e || BN_set_word(e, RSA_F4) != 1 || gen_uuid(out->host_id)) goto done;

    for (i = 0; i < 3; i++) {
        if (i < 2) {   /* root, host: fresh 2048-bit keys */
            rsa[i] = RSA_new();
            if (!rsa[i] || RSA_generate_key_ex(rsa[i], 2048, e, NULL) != 1) goto done;
        }
        key[i] = EVP_PKEY_new();
        cert = X509_new();
        if (!key[i] || !cert ||
            EVP_PKEY_set1_RSA(key[i], rsa[i]) != 1 ||
            X509_set_version(cert, 2) != 1 ||
            ASN1_INTEGER_set(X509_get_serialNumber(cert), (long)(i + 1)) != 1 ||
            ASN1_TIME_set_string(X509_getm_notBefore(cert), "250101000000Z") != 1 ||
            ASN1_TIME_set_string(X509_getm_notAfter(cert), "351231235959Z") != 1 ||
            X509_set_pubkey(cert, key[i]) != 1 ||
            add_ext(cert, "basicConstraints", i ? "critical,CA:FALSE" : "critical,CA:TRUE"))
            goto done;
        if (i == 2) {   /* device leaf: subjectKeyIdentifier = SHA1(pubkey) */
            if (X509_pubkey_digest(cert, EVP_sha1(), digest, &dlen) != 1 || dlen != 20)
                goto done;
            for (j = 0; j < dlen; j++) sprintf(ski + j * 2, "%02X", digest[j]);
            if (add_ext(cert, "subjectKeyIdentifier", ski)) goto done;
        }
        if (i && add_ext(cert, "keyUsage", "critical,digitalSignature,keyEncipherment"))
            goto done;
        /* All three are signed by the root key and must verify against it. */
        if (X509_sign(cert, key[0], EVP_sha256()) <= 0 ||
            X509_verify(cert, key[0]) != 1 ||
            pem_blob(0, cert, slot[i].buf, LOCKDOWN_PEM_CAP, slot[i].len))
            goto done;
        X509_free(cert); cert = NULL;
    }

    if (pem_blob(1, key[0], out->root_key, LOCKDOWN_PEM_CAP, &out->root_key_len) ||
        pem_blob(1, key[1], out->host_key, LOCKDOWN_PEM_CAP, &out->host_key_len))
        goto done;
    rc = LOCKDOWN_PAIR_OK;

done:
    if (bio) BIO_free(bio);
    if (e) BN_free(e);
    if (cert) X509_free(cert);
    for (i = 0; i < 3; i++) { if (key[i]) EVP_PKEY_free(key[i]); if (rsa[i]) RSA_free(rsa[i]); }
    erase(digest, sizeof(digest));
    if (rc != LOCKDOWN_PAIR_OK) lockdown_pair_record_clear(out);
    return rc;
}
