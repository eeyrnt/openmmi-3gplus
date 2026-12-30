/*
 * Host self-test for the iAP2 CSM codec (iap2_wire) and the MFi auth frames
 * (iap2_auth). No real identity: a fake signer stands in for the on-car one.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "iap2_auth.h"

/* Fake signer: 64-byte signature = the 32-byte digest twice. Lets the test
 * check the response frame carries exactly what sign() produced. */
static int fake_sign(void *ctx, const uint8_t *digest, size_t digest_len,
                     uint8_t *sig, size_t *sig_len)
{
	(void)ctx;
	if (digest_len != 32 || *sig_len < 64)
		return -1;
	memcpy(sig, digest, 32);
	memcpy(sig + 32, digest, 32);
	*sig_len = 64;
	return 0;
}

struct caught { int count; uint16_t id; uint8_t body[16384]; size_t len; };

static void catch_frame(void *user, uint16_t id, const uint8_t *body, size_t len)
{
	struct caught *c = user;
	c->count++;
	c->id = id;
	c->len = len;
	memcpy(c->body, body, len);
}

/* Encode a frame and feed it to the deframer in one-byte chunks (worst case for
 * reassembly), returning the single frame it produces. */
static struct caught roundtrip(uint16_t id, const uint8_t *body, size_t len)
{
	size_t flen, i;
	uint8_t *frame = iap2_frame_encode(id, body, len, &flen);
	struct iap2_deframer d;
	struct caught c = {0};
	assert(frame);
	iap2_deframer_init(&d);
	for (i = 0; i < flen; i++)
		assert(iap2_deframer_feed(&d, frame + i, 1, catch_frame, &c) == 0);
	iap2_deframer_free(&d);
	free(frame);
	return c;
}

int main(void)
{
	/* --- codec: params build and parse back --- */
	{
		struct iap2_buf b;
		struct iap2_param p;
		uint8_t u8;
		uint16_t u16;
		iap2_buf_init(&b);
		iap2_put_u8(&b, 10, 0x7F);
		iap2_put_u16(&b, 20, 0xBEEF);
		iap2_put_bytes(&b, 30, (const uint8_t *)"hi", 2);
		assert(!b.failed);
		assert(iap2_params_validate(b.data, b.len) == 0);
		assert(iap2_param_find(b.data, b.len, 10, &p) == 1 && iap2_param_u8(&p, &u8) == 0 && u8 == 0x7F);
		assert(iap2_param_find(b.data, b.len, 20, &p) == 1 && iap2_param_u16(&p, &u16) == 0 && u16 == 0xBEEF);
		assert(iap2_param_find(b.data, b.len, 30, &p) == 1 && p.len == 2 && memcmp(p.data, "hi", 2) == 0);
		assert(iap2_param_find(b.data, b.len, 99, &p) == 0);   /* absent */
		iap2_buf_free(&b);
	}
	/* a truncated list is rejected */
	{
		uint8_t bad[] = {0x00, 0x08, 0x00, 0x0A, 0x01};   /* claims len 8, only 5 bytes */
		assert(iap2_params_validate(bad, sizeof bad) == -1);
	}
	/* --- codec: frame round-trip survives byte-at-a-time reassembly --- */
	{
		uint8_t payload[300];
		size_t i;
		struct caught c;
		for (i = 0; i < sizeof payload; i++) payload[i] = (uint8_t)i;
		c = roundtrip(0x1234, payload, sizeof payload);
		assert(c.count == 1 && c.id == 0x1234 && c.len == sizeof payload);
		assert(memcmp(c.body, payload, sizeof payload) == 0);
	}

	/* --- auth: 0xAA01 certificate frame carries the whole cert as param 0 --- */
	{
		uint8_t cert[777];
		size_t i, flen;
		struct cpl_mfi mfi = {0};
		struct caught c;
		struct iap2_param p;
		uint8_t *frame;
		for (i = 0; i < sizeof cert; i++) cert[i] = (uint8_t)(i * 3 + 1);
		mfi.certificate = cert;
		mfi.certificate_len = sizeof cert;

		frame = cpl_auth_certificate_frame(&mfi, &flen);
		assert(frame);
		c = (struct caught){0};
		{
			struct iap2_deframer d;
			iap2_deframer_init(&d);
			assert(iap2_deframer_feed(&d, frame, flen, catch_frame, &c) == 0);
			iap2_deframer_free(&d);
		}
		free(frame);
		assert(c.count == 1 && c.id == CPL_IAP2_CERTIFICATE);
		assert(iap2_param_find(c.body, c.len, 0, &p) == 1);
		assert(p.len == sizeof cert && memcmp(p.data, cert, sizeof cert) == 0);
	}

	/* --- auth: 0xAA02 challenge -> 0xAA03 response signed by the signer --- */
	{
		uint8_t challenge[32];
		size_t i, flen;
		struct cpl_mfi mfi = {0};
		struct iap2_buf req;
		struct caught c;
		struct iap2_param p;
		uint8_t *frame;
		uint8_t cert[1] = {0};
		for (i = 0; i < 32; i++) challenge[i] = (uint8_t)(i + 100);
		mfi.certificate = cert; mfi.certificate_len = 1;
		mfi.ctx = NULL;
		mfi.sign = fake_sign;

		iap2_buf_init(&req);
		iap2_put_bytes(&req, 0, challenge, sizeof challenge);

		frame = cpl_auth_challenge_response_frame(&mfi, req.data, req.len, &flen);
		assert(frame);
		c = (struct caught){0};
		{
			struct iap2_deframer d;
			iap2_deframer_init(&d);
			assert(iap2_deframer_feed(&d, frame, flen, catch_frame, &c) == 0);
			iap2_deframer_free(&d);
		}
		free(frame);
		assert(c.count == 1 && c.id == CPL_IAP2_CHALLENGE_RESPONSE);
		assert(iap2_param_find(c.body, c.len, 0, &p) == 1 && p.len == 64);
		assert(memcmp(p.data, challenge, 32) == 0 && memcmp(p.data + 32, challenge, 32) == 0);

		/* wrong challenge length is rejected */
		{
			struct iap2_buf bad;
			iap2_buf_init(&bad);
			iap2_put_bytes(&bad, 0, challenge, 20);
			assert(cpl_auth_challenge_response_frame(&mfi, bad.data, bad.len, &flen) == NULL);
			iap2_buf_free(&bad);
		}
		/* missing parameter 0 is rejected */
		{
			struct iap2_buf bad;
			iap2_buf_init(&bad);
			iap2_put_u8(&bad, 7, 1);
			assert(cpl_auth_challenge_response_frame(&mfi, bad.data, bad.len, &flen) == NULL);
			iap2_buf_free(&bad);
		}
		iap2_buf_free(&req);
	}

	puts("cpl iap2 auth self-test OK");
	return 0;
}
