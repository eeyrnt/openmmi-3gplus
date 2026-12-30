/*
 * End-to-end host test of the whole software stack: a cpl_accessory on one side
 * and a scripted iPhone on the other, each on a real iAP2 link engine, bytes
 * pumped between them. No real identity (fake signer), no hardware. Asserts the
 * accessory brings the link up, identifies, completes MFi auth, starts CarPlay,
 * and sends all five subscriptions — the phone seeing each step in order.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "iap2_accessory.h"
#include "iap2_link.h"
#include "iap2_wire.h"
#include "iap2_link_packet.h"

static int fake_sign(void *ctx, const uint8_t *digest, size_t dlen, uint8_t *sig, size_t *slen)
{
	(void)ctx;
	if (dlen != 32 || *slen < 64) return -1;
	memcpy(sig, digest, 32); memcpy(sig + 32, digest, 32); *slen = 64;
	return 0;
}

/* The scripted phone's running state. */
struct phone {
	struct iap2_link_engine *link;
	struct iap2_deframer     df;
	int64_t now;
	int got_ident, got_cert, got_response, got_start, subs;
};

static void phone_send(struct phone *p, uint16_t id, const uint8_t *body, size_t len)
{
	size_t flen;
	uint8_t *frame = iap2_frame_encode(id, body, len, &flen);
	assert(frame);
	iap2_link_send(p->link, IAP2_SESSION_CONTROL, frame, flen, p->now);
	free(frame);
}

/* The phone's reaction to each control message the accessory sends. */
static void phone_on_frame(void *user, uint16_t id, const uint8_t *body, size_t len)
{
	struct phone *p = user;
	struct iap2_param pr;

	switch (id) {
	case 0x1D01: /* identification -> accept, then request the certificate */
		assert(iap2_param_find(body, len, 0, &pr) == 1); /* has a name */
		p->got_ident = 1;
		phone_send(p, 0x1D02, NULL, 0);                  /* accepted */
		phone_send(p, 0xAA00, NULL, 0);                  /* request certificate */
		break;
	case 0xAA01: { /* certificate -> send a challenge */
		uint8_t challenge[32];
		struct iap2_buf b;
		size_t i;
		assert(iap2_param_find(body, len, 0, &pr) == 1 && pr.len > 0);
		p->got_cert = 1;
		for (i = 0; i < 32; i++) challenge[i] = (uint8_t)(i + 7);
		iap2_buf_init(&b);
		iap2_put_bytes(&b, 0, challenge, sizeof challenge);
		phone_send(p, 0xAA02, b.data, b.len);
		iap2_buf_free(&b);
		break;
	}
	case 0xAA03: { /* signed response -> succeed, then report CarPlay available */
		struct iap2_buf b;
		size_t g;
		assert(iap2_param_find(body, len, 0, &pr) == 1 && pr.len == 64);
		p->got_response = 1;
		phone_send(p, 0xAA05, NULL, 0);                  /* authentication succeeded */
		iap2_buf_init(&b);
		g = iap2_group_begin(&b, 0);                     /* wired transport */
		iap2_put_u8(&b, 0, 1);                           /* available */
		iap2_group_end(&b, g);
		phone_send(p, 0x4300, b.data, b.len);            /* CarPlay availability */
		iap2_buf_free(&b);
		break;
	}
	case 0x4301:                     /* CarPlay start-session */
		p->got_start = 1;
		break;
	case 0x5000: case 0x5200: case 0xAE00: case 0x4157: case 0x4154:
		p->subs++;                   /* a Start*Updates subscription */
		break;
	default:
		break;
	}
}

static void phone_drain(struct phone *p)
{
	struct iap2_link_event ev;
	while (iap2_link_poll_event(p->link, &ev)) {
		if (ev.type == IAP2_EVENT_SESSION && ev.session_id == IAP2_SESSION_CONTROL)
			iap2_deframer_feed(&p->df, ev.bytes, ev.len, phone_on_frame, p);
		free(ev.bytes);
	}
}

int main(void)
{
	struct cpl_mfi mfi = {0};
	struct iap2_wired_config cfg = {0};
	uint8_t cert[400];
	struct cpl_accessory *acc;
	struct phone p = {0};
	const uint8_t *out;
	size_t n, i;
	int64_t t = 0;
	int iter;

	for (i = 0; i < sizeof cert; i++) cert[i] = (uint8_t)(i * 7 + 3);
	mfi.certificate = cert; mfi.certificate_len = sizeof cert; mfi.sign = fake_sign;
	cfg.name = "openmmi"; cfg.model = "A6 C7"; cfg.manufacturer = "openmmi";
	cfg.serial = "0001"; cfg.firmware_version = "0.1"; cfg.hardware_version = "9411";
	cfg.usb_interface = 3;
	cfg.ip_addresses[0] = "fe80::1"; cfg.ip_address_count = 1;
	cfg.airplay_port = 7000; cfg.public_key_hex = "00"; cfg.source_version = "1.0";

	acc = cpl_accessory_new(&cfg, &mfi);
	assert(acc);
	p.link = iap2_link_engine_new(&IAP2_LINK_CONFIG_WIRED);
	assert(p.link);
	iap2_deframer_init(&p.df);

	/* The accessory is the initiator; the phone answers. */
	cpl_accessory_start(acc, t);
	iap2_link_start(p.link, 0, t);
	p.now = t;

	for (iter = 0; iter < 1000; iter++) {
		int moved = 0;
		/* accessory -> phone */
		out = cpl_accessory_take_output(acc, &n);
		if (out && n) { iap2_link_feed(p.link, out, n, t); moved = 1; }
		/* phone reacts to whatever it received */
		phone_drain(&p);
		/* phone -> accessory */
		out = iap2_link_take_output(p.link, &n);
		if (out && n) { cpl_accessory_feed(acc, out, n, t); moved = 1; }

		if (cpl_accessory_state(acc) == CPL_STATE_CARPLAY_STARTED && p.subs == IAP2_SUBSCRIPTION_COUNT
		    && p.got_start)
			break;
		t += 1;
		cpl_accessory_advance_time(acc, t);
		iap2_link_advance_time(p.link, t);
		p.now = t;
		if (!moved && iter > 4) {
			/* nothing left to exchange: let a couple of idle ticks flush, then stop */
			if (iter > 20) break;
		}
	}

	assert(p.got_ident);
	assert(p.got_cert);
	assert(p.got_response);
	assert(p.got_start);
	assert(p.subs == IAP2_SUBSCRIPTION_COUNT);
	assert(cpl_accessory_state(acc) == CPL_STATE_CARPLAY_STARTED);
	assert(!cpl_accessory_link_dead(acc));

	iap2_deframer_free(&p.df);
	iap2_link_engine_free(p.link);
	cpl_accessory_free(acc);
	puts("cpl iap2 accessory end-to-end self-test OK");
	return 0;
}
