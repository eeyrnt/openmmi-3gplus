/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for cpl/lockdown_pair_record: generate a throwaway "device"
 * RSA key, feed its PKCS#1 public key in, and verify the produced pair record
 * with OpenSSL -- the three certs chain to the root, the device leaf carries the
 * device key, the root is a CA, and the HostID is a UUID. Throwaway keys only,
 * never a real device or Apple identity.
 */
#include "lockdown_pair_record.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <openssl/bio.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <openssl/bn.h>

static X509 *parse_cert(const char *pem, size_t len)
{
    BIO *b = BIO_new_mem_buf(pem, (int)len);
    X509 *c = b ? PEM_read_bio_X509(b, NULL, NULL, NULL) : NULL;
    if (b) BIO_free(b);
    return c;
}

int main(void)
{
    RSA *dev = RSA_new();
    BIGNUM *e = BN_new();
    BIO *pub = BIO_new(BIO_s_mem());
    char dev_pem[4096];
    int dev_len;
    lockdown_pair_record rec;
    X509 *root, *host, *devc;
    EVP_PKEY *rootpub, *devpub, *dev_evp;
    int rc;

    assert(dev && e && pub);
    assert(BN_set_word(e, RSA_F4) == 1);
    assert(RSA_generate_key_ex(dev, 2048, e, NULL) == 1);
    assert(PEM_write_bio_RSAPublicKey(pub, dev) == 1);  /* PKCS#1 "RSA PUBLIC KEY" */
    dev_len = BIO_read(pub, dev_pem, (int)sizeof(dev_pem) - 1);
    assert(dev_len > 0);
    dev_pem[dev_len] = 0;

    /* A non-PKCS#1 header is rejected. */
    assert(lockdown_pair_record_generate("-----BEGIN PUBLIC KEY-----\nx\n",
            30, "00000000-0000-4000-8000-000000000000", &rec) == LOCKDOWN_PAIR_ARG);

    rc = lockdown_pair_record_generate(dev_pem, (size_t)dev_len,
            "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE", &rec);
    assert(rc == LOCKDOWN_PAIR_OK);
    assert(strlen(rec.host_id) == 36);
    assert(rec.root_cert_len && rec.host_cert_len && rec.device_cert_len);
    assert(rec.root_key_len && rec.host_key_len);

    root = parse_cert(rec.root_cert, rec.root_cert_len);
    host = parse_cert(rec.host_cert, rec.host_cert_len);
    devc = parse_cert(rec.device_cert, rec.device_cert_len);
    assert(root && host && devc);

    rootpub = X509_get_pubkey(root);
    assert(rootpub);
    /* Every cert in the record is signed by the root. */
    assert(X509_verify(root, rootpub) == 1);
    assert(X509_verify(host, rootpub) == 1);
    assert(X509_verify(devc, rootpub) == 1);
    /* Root is a CA; the leaves are not. */
    assert(X509_check_ca(root) > 0);
    assert(X509_check_ca(host) == 0);

    /* The device leaf carries the iPhone's own public key, not a fresh one. */
    devpub = X509_get_pubkey(devc);
    dev_evp = EVP_PKEY_new();
    assert(devpub && dev_evp && EVP_PKEY_set1_RSA(dev_evp, dev) == 1);
    assert(EVP_PKEY_cmp(devpub, dev_evp) == 1);

    EVP_PKEY_free(rootpub); EVP_PKEY_free(devpub); EVP_PKEY_free(dev_evp);
    X509_free(root); X509_free(host); X509_free(devc);
    lockdown_pair_record_clear(&rec);
    BIO_free(pub); BN_free(e); RSA_free(dev);

    printf("cpl lockdown_pair_record self-test OK\n");
    return 0;
}
