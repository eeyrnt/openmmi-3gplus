/*
 * Host self-test for the iAP2 link packet + SYN codec (iap2_link_packet).
 * Shows a CarPlay auth frame travelling as the payload of a link data packet.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "iap2_link_packet.h"
#include "iap2_auth.h"

int main(void)
{
	/* checksum: covered bytes + result sum to zero mod 256 */
	{
		uint8_t b[] = {0x01, 0x02, 0x03};
		uint8_t c = iap2_link_checksum(b, sizeof b);
		unsigned sum = b[0] + b[1] + b[2] + c;
		assert((sum & 0xFF) == 0);
	}

	/* data packet round-trip, payload = a real 0xAA01 certificate CSM frame */
	{
		uint8_t cert[500], frame_buf[700], pkt[800];
		size_t i, flen, plen;
		struct cpl_mfi mfi = {0};
		uint8_t *frame;
		struct iap2_lpacket in, out;
		long consumed;

		for (i = 0; i < sizeof cert; i++) cert[i] = (uint8_t)(i * 5 + 2);
		mfi.certificate = cert; mfi.certificate_len = sizeof cert;
		frame = cpl_auth_certificate_frame(&mfi, &flen);
		assert(frame && flen <= sizeof frame_buf);
		memcpy(frame_buf, frame, flen);
		free(frame);

		in.control = IAP2_CTL_ACK;   /* a data packet is ACK + payload */
		in.seq = 100; in.ack = 7; in.session = IAP2_SESSION_CONTROL;
		in.payload = frame_buf; in.payload_len = flen;
		plen = iap2_lpacket_encode(&in, pkt, sizeof pkt);
		assert(plen == flen + IAP2_LINK_HEADER_BYTES + 1);
		assert(pkt[0] == 0xFF && pkt[1] == 0x5A);

		consumed = iap2_lpacket_parse(pkt, plen, &out);
		assert(consumed == (long)plen);
		assert(out.control == IAP2_CTL_ACK && out.seq == 100 && out.ack == 7);
		assert(out.session == IAP2_SESSION_CONTROL);
		assert(out.payload_len == flen && memcmp(out.payload, frame_buf, flen) == 0);
	}

	/* header-only packet (an ACK) round-trips */
	{
		uint8_t pkt[16];
		struct iap2_lpacket in = {0}, out;
		size_t plen;
		in.control = IAP2_CTL_ACK; in.seq = 50; in.ack = 99; in.session = 0;
		plen = iap2_lpacket_encode(&in, pkt, sizeof pkt);
		assert(plen == IAP2_LINK_HEADER_BYTES);
		assert(iap2_lpacket_parse(pkt, plen, &out) == (long)plen);
		assert(out.payload == NULL && out.ack == 99 && out.seq == 50);
	}

	/* corrupt header checksum and payload checksum are both caught */
	{
		uint8_t cert[4] = {1,2,3,4}, pkt[64];
		struct cpl_mfi mfi = {0};
		uint8_t *frame; size_t flen, plen;
		struct iap2_lpacket in, out;
		mfi.certificate = cert; mfi.certificate_len = sizeof cert;
		frame = cpl_auth_certificate_frame(&mfi, &flen);
		in.control = IAP2_CTL_ACK; in.seq = 1; in.ack = 1; in.session = 10;
		in.payload = frame; in.payload_len = flen;
		plen = iap2_lpacket_encode(&in, pkt, sizeof pkt);
		free(frame);
		pkt[5] ^= 0xFF;                      /* flip seq: header checksum now wrong */
		assert(iap2_lpacket_parse(pkt, plen, &out) == -1);
		pkt[5] ^= 0xFF;                      /* restore */
		assert(iap2_lpacket_parse(pkt, plen, &out) > 0);
		pkt[plen - 1] ^= 0xFF;               /* flip payload checksum */
		assert(iap2_lpacket_parse(pkt, plen, &out) == -1);
	}

	/* truncation: parser asks for more, bad marker is rejected */
	{
		uint8_t pkt[16];
		struct iap2_lpacket in = {0}, out;
		size_t plen;
		in.control = IAP2_CTL_ACK; in.seq = 1; in.ack = 1;
		plen = iap2_lpacket_encode(&in, pkt, sizeof pkt);
		assert(iap2_lpacket_parse(pkt, 3, &out) == 0);     /* header incomplete */
		pkt[0] = 0x00;
		assert(iap2_lpacket_parse(pkt, plen, &out) == -1); /* no FF 5A */
	}

	/* SYN handshake payload round-trips, sessions and all */
	{
		struct iap2_sync_payload syn = {0}, got;
		uint8_t bytes[64];
		size_t n;
		syn.max_outgoing = 4;
		syn.max_length = IAP2_LINK_MAX_PACKET_BYTES;
		syn.retransmission_timeout_ms = 0;   /* wired = zero-ack */
		syn.ack_timeout_ms = 0;
		syn.sessions[0] = (struct iap2_session_descriptor){IAP2_SESSION_CONTROL, 0, 2};
		syn.sessions[1] = (struct iap2_session_descriptor){IAP2_SESSION_EA, 2, 1};
		syn.session_count = 2;
		n = iap2_sync_encode(&syn, bytes, sizeof bytes);
		assert(n == 10 + 2 * 3 && bytes[0] == 1 && bytes[1] == 4);
		assert(iap2_sync_decode(bytes, n, &got) == 0);
		assert(got.max_outgoing == 4 && got.max_length == IAP2_LINK_MAX_PACKET_BYTES);
		assert(got.session_count == 2);
		assert(got.sessions[0].id == IAP2_SESSION_CONTROL && got.sessions[0].version == 2);
		assert(got.sessions[1].id == IAP2_SESSION_EA && got.sessions[1].type == 2);
		/* a non-1 version byte is rejected */
		bytes[0] = 2;
		assert(iap2_sync_decode(bytes, n, &got) == -1);
	}

	/* the bring-up marker is the documented six bytes */
	{
		static const uint8_t want[6] = {0xFF, 0x55, 0x02, 0x00, 0xEE, 0x10};
		assert(memcmp(IAP2_LINK_MARKER, want, 6) == 0);
	}

	puts("cpl iap2 link-packet self-test OK");
	return 0;
}
