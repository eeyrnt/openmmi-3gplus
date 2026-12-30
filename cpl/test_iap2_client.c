/*
 * Host self-test for the control-session driver (iap2_client): a scripted phone
 * drives the whole wired bring-up — identification, the MFi auth handshake, and
 * CarPlay start — with a fake signer (no real identity).
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "iap2_client.h"
#include "iap2_wire.h"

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

/* Decode a single CSM frame into this scratch record. */
static struct { uint16_t id; uint8_t body[16384]; size_t len; } DEC;
static void cb(void *u, uint16_t id, const uint8_t *b, size_t n)
{
	(void)u; DEC.id = id; DEC.len = n; memcpy(DEC.body, b, n);
}
static void decode(const uint8_t *frame, size_t flen)
{
	struct iap2_deframer d;
	DEC.id = 0; DEC.len = 0;
	iap2_deframer_init(&d);
	assert(iap2_deframer_feed(&d, frame, flen, cb, NULL) == 0);
	iap2_deframer_free(&d);
}

int main(void)
{
	uint8_t cert[400];
	size_t i, flen, olen;
	struct cpl_mfi mfi = {0};
	struct iap2_wired_config cfg = {0};
	struct cpl_client c;
	struct iap2_param p;
	uint8_t *frame, *out;
	enum cpl_client_action act;

	for (i = 0; i < sizeof cert; i++) cert[i] = (uint8_t)(i * 11 + 5);
	mfi.certificate = cert; mfi.certificate_len = sizeof cert;
	mfi.sign = fake_sign;

	cfg.name = "openmmi"; cfg.model = "A6 C7"; cfg.manufacturer = "openmmi";
	cfg.serial = "0001"; cfg.firmware_version = "0.1"; cfg.hardware_version = "9411";
	cfg.usb_interface = 3;
	cfg.ip_addresses[0] = "fe80::1"; cfg.ip_address_count = 1;
	cfg.airplay_port = 7000; cfg.public_key_hex = "00"; cfg.source_version = "1.0";

	cpl_client_init(&c, &cfg, &mfi);

	/* 1. identification frame: 0x1D01 with name at 0 and the USB transport group */
	frame = cpl_client_identification_frame(&c, &flen);
	assert(frame);
	decode(frame, flen);
	free(frame);
	assert(DEC.id == IAP2_MSG_IDENTIFICATION_INFORMATION);
	assert(iap2_param_find(DEC.body, DEC.len, 0, &p) == 1);   /* name */
	assert(p.len == strlen("openmmi") + 1 && memcmp(p.data, "openmmi", 7) == 0);
	assert(iap2_param_find(DEC.body, DEC.len, 6, &p) == 1 && p.len >= 2);   /* messages sent */
	assert(iap2_param_find(DEC.body, DEC.len, 16, &p) == 1);  /* USB host transport group */

	/* 2. phone accepts identification */
	act = cpl_client_handle(&c, IAP2_MSG_IDENTIFICATION_ACCEPTED, NULL, 0, &out, &olen);
	assert(act == CPL_ACT_IDENT_ACCEPTED && out == NULL);
	assert(c.state == CPL_STATE_AUTHENTICATING);

	/* 3. phone requests the certificate -> we send 0xAA01 with cert at param 0 */
	act = cpl_client_handle(&c, IAP2_MSG_REQUEST_AUTHENTICATION_CERTIFICATE, NULL, 0, &out, &olen);
	assert(act == CPL_ACT_SENT_CERTIFICATE && out);
	decode(out, olen); free(out);
	assert(DEC.id == IAP2_MSG_AUTHENTICATION_CERTIFICATE);
	assert(iap2_param_find(DEC.body, DEC.len, 0, &p) == 1);
	assert(p.len == sizeof cert && memcmp(p.data, cert, sizeof cert) == 0);

	/* 4. phone sends a 32-byte challenge -> we sign and send 0xAA03 */
	{
		uint8_t challenge[32];
		struct iap2_buf req;
		for (i = 0; i < 32; i++) challenge[i] = (uint8_t)(i + 200);
		iap2_buf_init(&req);
		iap2_put_bytes(&req, 0, challenge, sizeof challenge);
		act = cpl_client_handle(&c, IAP2_MSG_REQUEST_AUTHENTICATION_CHALLENGE_RESPONSE,
		                        req.data, req.len, &out, &olen);
		iap2_buf_free(&req);
		assert(act == CPL_ACT_SENT_RESPONSE && out);
		decode(out, olen); free(out);
		assert(DEC.id == IAP2_MSG_AUTHENTICATION_RESPONSE);
		assert(iap2_param_find(DEC.body, DEC.len, 0, &p) == 1 && p.len == 64);
		assert(memcmp(p.data, challenge, 32) == 0 && memcmp(p.data + 32, challenge, 32) == 0);
	}

	/* 5. authentication succeeded */
	act = cpl_client_handle(&c, IAP2_MSG_AUTHENTICATION_SUCCEEDED, NULL, 0, &out, &olen);
	assert(act == CPL_ACT_AUTH_SUCCEEDED && c.state == CPL_STATE_AUTHENTICATED);

	/* 6. CarPlay availability (wired=1) -> we send 0x4301 start-session */
	{
		struct iap2_buf avail;
		size_t g;
		iap2_buf_init(&avail);
		g = iap2_group_begin(&avail, 0);   /* wired transport group */
		iap2_put_u8(&avail, 0, 1);         /* available */
		iap2_group_end(&avail, g);
		act = cpl_client_handle(&c, IAP2_MSG_CARPLAY_AVAILABILITY, avail.data, avail.len, &out, &olen);
		iap2_buf_free(&avail);
		assert(act == CPL_ACT_SENT_START_SESSION && out);
		decode(out, olen); free(out);
		assert(DEC.id == IAP2_MSG_CARPLAY_START_SESSION);
		assert(iap2_param_find(DEC.body, DEC.len, 2, &p) == 1 && p.len == 4);   /* AirPlay port u32 */
		assert(c.state == CPL_STATE_CARPLAY_STARTED);
	}

	/* 7. post-auth subscriptions: all five Start*Updates, in order */
	{
		static const uint16_t expect[IAP2_SUBSCRIPTION_COUNT] = {
			IAP2_MSG_START_NOW_PLAYING_UPDATES, IAP2_MSG_START_ROUTE_GUIDANCE_UPDATES,
			IAP2_MSG_START_POWER_UPDATES, IAP2_MSG_START_COMMUNICATIONS_UPDATES,
			IAP2_MSG_START_CALL_STATE_UPDATES
		};
		int k;
		for (k = 0; k < IAP2_SUBSCRIPTION_COUNT; k++) {
			out = cpl_client_subscription_frame(&c, k, &olen);
			assert(out);
			decode(out, olen); free(out);
			assert(DEC.id == expect[k]);
		}
		/* now-playing carries the MediaItemAttributes and PlaybackAttributes groups */
		out = cpl_client_subscription_frame(&c, 0, &olen);
		decode(out, olen); free(out);
		assert(iap2_param_find(DEC.body, DEC.len, 0, &p) == 1);
		assert(iap2_param_find(DEC.body, DEC.len, 1, &p) == 1);
		/* out of range -> NULL */
		assert(cpl_client_subscription_frame(&c, IAP2_SUBSCRIPTION_COUNT, &olen) == NULL);
		assert(cpl_client_subscription_frame(&c, -1, &olen) == NULL);
	}

	/* availability with wired=0 is reported, no frame */
	{
		struct cpl_client c2;
		struct iap2_buf avail;
		size_t g;
		cpl_client_init(&c2, &cfg, &mfi);
		c2.state = CPL_STATE_AUTHENTICATED;
		iap2_buf_init(&avail);
		g = iap2_group_begin(&avail, 0);
		iap2_put_u8(&avail, 0, 0);
		iap2_group_end(&avail, g);
		act = cpl_client_handle(&c2, IAP2_MSG_CARPLAY_AVAILABILITY, avail.data, avail.len, &out, &olen);
		iap2_buf_free(&avail);
		assert(act == CPL_ACT_CARPLAY_UNAVAILABLE && out == NULL);
	}

	puts("cpl iap2 client self-test OK");
	return 0;
}
