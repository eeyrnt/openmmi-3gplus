/*
 * End-to-end host test for the file-backed MFi signer (mfi_local.c), using a
 * throwaway identity, never a real one. test.sh generates a P-256 key and a
 * self-signed certificate (a stand-in for the PKCS#7 the real installer drops
 * in), then runs this with:
 *   argv[1]  a directory holding a matching identity.pk8 + certificate.p7b
 *   argv[2]  a directory whose key does NOT match its certificate
 *
 * It loads the good identity, signs a fixed digest, and verifies the signature
 * against the public key in the certificate — the full "add the key, sign the
 * iPhone's challenge" path. Then it checks the loader rejects a mismatch and a
 * missing directory.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

#include "mfi_local.h"

/* Verify a 64-byte r||s signature over `digest` against the public key inside a
 * certificate DER. Returns 1 if valid. */
static int verify(const uint8_t *cert, long cert_len,
                  const uint8_t digest[32], const uint8_t sig[64])
{
	const unsigned char *p = cert;
	X509 *x = d2i_X509(NULL, &p, cert_len);
	EVP_PKEY *pub = x ? X509_get_pubkey(x) : NULL;
	ECDSA_SIG *es = ECDSA_SIG_new();
	BIGNUM *r = BN_bin2bn(sig, 32, NULL), *s = BN_bin2bn(sig + 32, 32, NULL);
	unsigned char der[80];
	unsigned char *dp = der;
	int der_len, ok = 0;
	EVP_PKEY_CTX *ctx = NULL;

	if (pub && es && r && s && ECDSA_SIG_set0(es, r, s) == 1 &&
	    (der_len = i2d_ECDSA_SIG(es, &dp)) > 0 &&
	    (ctx = EVP_PKEY_CTX_new(pub, NULL)) && EVP_PKEY_verify_init(ctx) == 1)
		ok = EVP_PKEY_verify(ctx, der, (size_t)der_len, digest, 32) == 1;

	EVP_PKEY_CTX_free(ctx);
	ECDSA_SIG_free(es);   /* frees r, s once set0 succeeded */
	EVP_PKEY_free(pub);
	X509_free(x);
	return ok;
}

static long slurp(const char *dir, const char *name, uint8_t *buf, long cap)
{
	char path[4096];
	snprintf(path, sizeof path, "%s/%s", dir, name);
	FILE *f = fopen(path, "rb");
	long n = f ? (long)fread(buf, 1, (size_t)cap, f) : -1;
	if (f) fclose(f);
	return n;
}

int main(int argc, char **argv)
{
	uint8_t digest[32], sig[64], cert[16384];
	size_t sig_len = sizeof sig, i;
	long cert_len;
	struct cpl_mfi *mfi;

	assert(argc == 3);
	for (i = 0; i < 32; i++) digest[i] = (uint8_t)(i * 7 + 1);

	/* Good identity: loads, signs, and the signature verifies. */
	mfi = cpl_mfi_local_load(argv[1]);
	assert(mfi != NULL);
	assert(mfi->certificate != NULL && mfi->certificate_len > 0);
	assert(mfi->sign(mfi->ctx, digest, 32, sig, &sig_len) == 0);
	assert(sig_len == 64);
	cert_len = slurp(argv[1], "certificate.p7b", cert, sizeof cert);
	assert(cert_len > 0);
	assert(verify(cert, cert_len, digest, sig) == 1);

	/* A wrong digest must not verify against that signature. */
	{
		uint8_t other[32];
		memcpy(other, digest, 32);
		other[0] ^= 0xFF;
		assert(verify(cert, cert_len, other, sig) == 0);
	}
	/* The signer refuses a non-32-byte digest and a too-small buffer. */
	{
		size_t n = sizeof sig;
		assert(mfi->sign(mfi->ctx, digest, 20, sig, &n) == -1);
		n = 10;
		assert(mfi->sign(mfi->ctx, digest, 32, sig, &n) == -1);
	}
	cpl_mfi_local_free(mfi);

	/* Key that does not match the certificate: load fails. */
	assert(cpl_mfi_local_load(argv[2]) == NULL);
	/* Missing directory: load fails, no crash. */
	assert(cpl_mfi_local_load("/no/such/identity/dir") == NULL);

	puts("cpl mfi_local self-test OK");
	return 0;
}
