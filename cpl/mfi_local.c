/*
 * File-backed MFi signer. See mfi_local.h. Follows bmw-cic-mmi
 * cpl/src/mfi/mfi_local.c (GPL-3.0); signs with OpenSSL on the host instead of
 * mbed TLS, same interface and file formats.
 *
 * No Apple identity is stored here. certificate.p7b and identity.pk8 are
 * supplied on the car by the installer; .gitignore keeps them out of the repo.
 */
#define _POSIX_C_SOURCE 200809L
#include "mfi_local.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>

#define MAX_FILE_BYTES 16384

struct mfi_local {
	struct cpl_mfi base;
	uint8_t       *certificate;
	EVP_PKEY      *key;
};

static void logerr(const char *msg)
{
	fprintf(stderr, "mfi: %s\n", msg);
}

/* Is `needle` (n bytes) a substring of `hay` (h bytes)? Local, so the build
 * does not depend on memmem (not in C99, absent on some targets). */
static int contains(const uint8_t *hay, size_t h, const uint8_t *needle, size_t n)
{
	size_t i;
	if (n == 0 || n > h)
		return 0;
	for (i = 0; i + n <= h; i++)
		if (hay[i] == needle[0] && memcmp(hay + i, needle, n) == 0)
			return 1;
	return 0;
}

static uint8_t *read_file(const char *dir, const char *name, size_t *len)
{
	char path[4096];
	FILE *f;
	uint8_t *buf;
	if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, name) >= sizeof path)
		return NULL;
	if (!(f = fopen(path, "rb")))
		return NULL;
	buf = malloc(MAX_FILE_BYTES);
	*len = buf ? fread(buf, 1, MAX_FILE_BYTES, f) : 0;
	fclose(f);
	if (*len == 0) {
		free(buf);
		return NULL;
	}
	return buf;
}

/* Raw ECDSA over the 32-byte digest; signature written as r || s (64 bytes). */
static int local_sign(void *ctx, const uint8_t *digest, size_t digest_len,
                      uint8_t *sig, size_t *sig_len)
{
	EVP_PKEY *key = ctx;
	EVP_PKEY_CTX *pctx = NULL;
	ECDSA_SIG *es = NULL;
	const BIGNUM *r, *s;
	unsigned char der[80];
	const unsigned char *p = der;
	size_t der_len = sizeof der;
	int rc = -1;

	if (digest_len != 32 || *sig_len < 64)
		return -1;
	if (!(pctx = EVP_PKEY_CTX_new(key, NULL)))
		return -1;
	/* No message digest set => the input is signed as the digest (raw). */
	if (EVP_PKEY_sign_init(pctx) == 1 &&
	    EVP_PKEY_sign(pctx, der, &der_len, digest, digest_len) == 1 &&
	    (es = d2i_ECDSA_SIG(NULL, &p, (long)der_len)) != NULL) {
		ECDSA_SIG_get0(es, &r, &s);
		if (BN_bn2binpad(r, sig, 32) == 32 && BN_bn2binpad(s, sig + 32, 32) == 32) {
			*sig_len = 64;
			rc = 0;
		}
	}
	ECDSA_SIG_free(es);
	EVP_PKEY_CTX_free(pctx);
	return rc;
}

/* The key's uncompressed public point (04 || X || Y, 65 bytes for P-256) must
 * appear verbatim inside the certificate, as it does for a P-256 X.509/PKCS#7.
 * Avoids parsing PKCS#7 just to compare two keys (as bmw-cic does). */
static int key_matches_cert(struct mfi_local *m)
{
	unsigned char *pub = NULL;
	size_t pub_len = EVP_PKEY_get1_encoded_public_key(m->key, &pub);
	int ok = pub_len == 65 &&
	         contains(m->certificate, m->base.certificate_len, pub, pub_len);
	OPENSSL_free(pub);
	return ok ? 0 : -1;
}

static EVP_PKEY *load_p256_key(const char *dir)
{
	size_t len = 0;
	uint8_t *buf = read_file(dir, "identity.pk8", &len);
	const unsigned char *p = buf;
	EVP_PKEY *key = NULL;
	char group[32] = {0};
	size_t glen = 0;

	if (!buf) {
		logerr("no identity.pk8 in the identity directory");
		return NULL;
	}
	key = d2i_AutoPrivateKey(NULL, &p, (long)len);
	memset(buf, 0, len);   /* the key material does not linger in this buffer */
	free(buf);
	if (!key) {
		logerr("identity.pk8 is not an unencrypted PKCS#8 private key");
		return NULL;
	}
	if (EVP_PKEY_get_base_id(key) != EVP_PKEY_EC ||
	    EVP_PKEY_get_group_name(key, group, sizeof group, &glen) != 1 ||
	    strcmp(group, "prime256v1") != 0) {   /* P-256's OpenSSL name */
		logerr("identity.pk8 is not a P-256 key");
		EVP_PKEY_free(key);
		return NULL;
	}
	return key;
}

struct cpl_mfi *cpl_mfi_local_load(const char *directory)
{
	struct mfi_local *m = calloc(1, sizeof *m);
	if (!m)
		return NULL;

	m->certificate = read_file(directory, "certificate.p7b", &m->base.certificate_len);
	if (!m->certificate) {
		logerr("no certificate.p7b in the identity directory");
		goto fail;
	}
	if (!(m->key = load_p256_key(directory)))
		goto fail;

	m->base.certificate = m->certificate;
	m->base.ctx = m->key;
	m->base.sign = local_sign;

	if (key_matches_cert(m) != 0) {
		logerr("identity.pk8 does not match certificate.p7b");
		goto fail;
	}
	return &m->base;

fail:
	cpl_mfi_local_free(m ? &m->base : NULL);
	return NULL;
}

void cpl_mfi_local_free(struct cpl_mfi *mfi)
{
	struct mfi_local *m = (struct mfi_local *)mfi;
	if (!m)
		return;
	EVP_PKEY_free(m->key);
	free(m->certificate);
	free(m);
}
