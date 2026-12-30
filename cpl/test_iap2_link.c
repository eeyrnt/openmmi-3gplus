/*
 * Host self-test for the iAP2 link engine (iap2_link). Two engines are run
 * against each other in a loopback: each one's output bytes are fed to the
 * other. This exercises the whole bring-up (marker, SYN, SYN+ACK, ACK) and the
 * data path without a real iPhone. Wired (zero-ack) config, the USB case.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "iap2_link.h"
#include "iap2_auth.h"

/* Move all pending output from src to dst until both are quiet. */
static void pump(struct iap2_link_engine *a, struct iap2_link_engine *b)
{
	int i;
	for (i = 0; i < 100; i++) {
		size_t la = 0, lb = 0;
		const uint8_t *oa = iap2_link_take_output(a, &la);
		uint8_t *copy_a = la ? memcpy(malloc(la), oa, la) : NULL;
		const uint8_t *ob = iap2_link_take_output(b, &lb);
		uint8_t *copy_b = lb ? memcpy(malloc(lb), ob, lb) : NULL;
		if (copy_a) { iap2_link_feed(b, copy_a, la, 0); free(copy_a); }
		if (copy_b) { iap2_link_feed(a, copy_b, lb, 0); free(copy_b); }
		if (!la && !lb)
			return;
	}
	assert(!"loopback did not settle");
}

/* Drain events; return bytes of the first SESSION event (caller frees), and
 * report through *writable whether a WRITABLE(1) event was seen. */
static uint8_t *take_session(struct iap2_link_engine *e, int *session_id, size_t *len, int *writable)
{
	struct iap2_link_event ev;
	uint8_t *payload = NULL;
	while (iap2_link_poll_event(e, &ev)) {
		if (ev.type == IAP2_EVENT_WRITABLE && ev.value == 1 && writable)
			*writable = 1;
		if (ev.type == IAP2_EVENT_SESSION && !payload) {
			payload = ev.bytes;
			*session_id = ev.session_id;
			*len = ev.len;
		} else {
			free(ev.bytes);
		}
	}
	return payload;
}

int main(void)
{
	struct iap2_link_engine *a = iap2_link_engine_new(&IAP2_LINK_CONFIG_WIRED);
	struct iap2_link_engine *b = iap2_link_engine_new(&IAP2_LINK_CONFIG_WIRED);
	int wa = 0, wb = 0, sid = 0;
	size_t len = 0;
	uint8_t *got;
	assert(a && b);

	/* Bring-up: a is the initiator (USB side), b stands in for the phone. */
	iap2_link_start(a, 1, 0);
	iap2_link_start(b, 0, 0);
	pump(a, b);
	assert(iap2_link_state(a) == IAP2_LINK_NORMAL);
	assert(iap2_link_state(b) == IAP2_LINK_NORMAL);
	assert(iap2_link_writable(a) && iap2_link_writable(b));
	(void)take_session(a, &sid, &len, &wa);
	(void)take_session(b, &sid, &len, &wb);
	assert(wa && wb);   /* both saw the link come up */

	/* a sends a real 0xAA01 certificate CSM frame on the control session. */
	{
		uint8_t cert[400];
		size_t i, flen;
		struct cpl_mfi mfi = {0};
		uint8_t *frame;
		for (i = 0; i < sizeof cert; i++) cert[i] = (uint8_t)(i * 7 + 3);
		mfi.certificate = cert; mfi.certificate_len = sizeof cert;
		frame = cpl_auth_certificate_frame(&mfi, &flen);
		assert(frame);
		assert(iap2_link_send(a, IAP2_SESSION_CONTROL, frame, flen, 0) == 0);
		pump(a, b);

		got = take_session(b, &sid, &len, &wb);
		assert(got && sid == IAP2_SESSION_CONTROL && len == flen);
		assert(memcmp(got, frame, flen) == 0);

		free(got);
		free(frame);
	}

	/* the phone replies on the control session; a delivers it in order */
	{
		const uint8_t reply[] = {0x40, 0x40, 0x00, 0x06, 0xAA, 0x05};  /* auth-succeeded */
		assert(iap2_link_send(b, IAP2_SESSION_CONTROL, reply, sizeof reply, 0) == 0);
		pump(a, b);
		got = take_session(a, &sid, &len, &wa);
		assert(got && sid == IAP2_SESSION_CONTROL && len == sizeof reply);
		assert(memcmp(got, reply, sizeof reply) == 0);
		free(got);
	}

	/* a reset from the peer kills the link cleanly */
	{
		struct iap2_link_engine *c = iap2_link_engine_new(&IAP2_LINK_CONFIG_WIRED);
		struct iap2_link_engine *d = iap2_link_engine_new(&IAP2_LINK_CONFIG_WIRED);
		uint8_t rst[IAP2_LINK_HEADER_BYTES];
		struct iap2_lpacket p = {0};
		size_t n;
		iap2_link_start(c, 1, 0); iap2_link_start(d, 0, 0);
		pump(c, d);
		assert(iap2_link_state(c) == IAP2_LINK_NORMAL);
		p.control = IAP2_CTL_RST;
		n = iap2_lpacket_encode(&p, rst, sizeof rst);
		iap2_link_feed(c, rst, n, 0);
		assert(iap2_link_state(c) == IAP2_LINK_DEAD);
		iap2_link_engine_free(c);
		iap2_link_engine_free(d);
	}

	iap2_link_engine_free(a);
	iap2_link_engine_free(b);
	puts("cpl iap2 link-engine self-test OK");
	return 0;
}
