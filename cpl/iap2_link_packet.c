/* iAP2 link packet + SYN codec. See iap2_link_packet.h. Ported from
 * bmw-cic-mmi cpl/src/iap2/iap2_link.c (GPL-3.0). */
#include "iap2_link_packet.h"

#include <string.h>

#define SYNC_FIXED_BYTES 10
#define SYNC_VERSION     1

const uint8_t IAP2_LINK_MARKER[6] = {0xFF, 0x55, 0x02, 0x00, 0xEE, 0x10};

uint8_t iap2_link_checksum(const uint8_t *bytes, size_t len)
{
	unsigned sum = 0;
	size_t i;
	for (i = 0; i < len; i++)
		sum += bytes[i];
	return (uint8_t)(0u - sum);
}

static unsigned rd16(const uint8_t *p) { return ((unsigned)p[0] << 8) | p[1]; }

size_t iap2_lpacket_encode(const struct iap2_lpacket *p, uint8_t *out, size_t out_size)
{
	int has_payload = p->payload && p->payload_len > 0;
	size_t length;
	if (has_payload && p->payload_len > IAP2_LINK_MAX_PAYLOAD_BYTES)
		return 0;
	length = has_payload ? p->payload_len + IAP2_LINK_HEADER_BYTES + 1 : IAP2_LINK_HEADER_BYTES;
	if (out_size < length)
		return 0;
	out[0] = 0xFF;
	out[1] = 0x5A;
	out[2] = (uint8_t)(length >> 8);
	out[3] = (uint8_t)length;
	out[4] = p->control;
	out[5] = p->seq;
	out[6] = p->ack;
	out[7] = p->session;
	out[8] = iap2_link_checksum(out, 8);
	if (has_payload) {
		memcpy(out + IAP2_LINK_HEADER_BYTES, p->payload, p->payload_len);
		out[length - 1] = iap2_link_checksum(p->payload, p->payload_len);
	}
	return length;
}

long iap2_lpacket_parse(const uint8_t *buf, size_t len, struct iap2_lpacket *out)
{
	size_t length, payload_len;
	if (len < 2)
		return 0;
	if (buf[0] != 0xFF || buf[1] != 0x5A)
		return -1;                         /* caller resyncs */
	if (len < IAP2_LINK_HEADER_BYTES)
		return 0;
	length = rd16(buf + 2);
	if (length < IAP2_LINK_HEADER_BYTES || length > IAP2_LINK_MAX_PACKET_BYTES)
		return -1;
	if (iap2_link_checksum(buf, 8) != buf[8])
		return -1;
	if (len < length)
		return 0;                          /* need the rest of the packet */

	out->control = buf[4];
	out->seq     = buf[5];
	out->ack     = buf[6];
	out->session = buf[7];
	if (length == IAP2_LINK_HEADER_BYTES) {
		out->payload = NULL;
		out->payload_len = 0;
		return (long)length;
	}
	/* A packet with a payload is header + payload + 1 checksum byte. */
	if (length < IAP2_LINK_HEADER_BYTES + 1 + 1)
		return -1;
	payload_len = length - IAP2_LINK_HEADER_BYTES - 1;
	if (iap2_link_checksum(buf + IAP2_LINK_HEADER_BYTES, payload_len) != buf[length - 1])
		return -1;
	out->payload = buf + IAP2_LINK_HEADER_BYTES;
	out->payload_len = payload_len;
	return (long)length;
}

size_t iap2_sync_encode(const struct iap2_sync_payload *s, uint8_t *out, size_t out_size)
{
	size_t need = SYNC_FIXED_BYTES + (size_t)s->session_count * 3;
	int i;
	if (s->session_count < 0 || s->session_count > IAP2_LINK_MAX_SESSIONS || out_size < need)
		return 0;
	out[0] = SYNC_VERSION;
	out[1] = (uint8_t)s->max_outgoing;
	out[2] = (uint8_t)(s->max_length >> 8);
	out[3] = (uint8_t)s->max_length;
	out[4] = (uint8_t)(s->retransmission_timeout_ms >> 8);
	out[5] = (uint8_t)s->retransmission_timeout_ms;
	out[6] = (uint8_t)(s->ack_timeout_ms >> 8);
	out[7] = (uint8_t)s->ack_timeout_ms;
	out[8] = (uint8_t)s->max_retransmissions;
	out[9] = (uint8_t)s->max_acks;
	for (i = 0; i < s->session_count; i++) {
		out[10 + i * 3] = s->sessions[i].id;
		out[11 + i * 3] = s->sessions[i].type;
		out[12 + i * 3] = s->sessions[i].version;
	}
	return need;
}

int iap2_sync_decode(const uint8_t *b, size_t len, struct iap2_sync_payload *s)
{
	size_t i;
	if (len < SYNC_FIXED_BYTES || b[0] != SYNC_VERSION)
		return -1;
	memset(s, 0, sizeof *s);
	s->max_outgoing = b[1];
	s->max_length = (b[2] << 8) | b[3];
	s->retransmission_timeout_ms = (b[4] << 8) | b[5];
	s->ack_timeout_ms = (b[6] << 8) | b[7];
	s->max_retransmissions = b[8];
	s->max_acks = b[9];
	for (i = SYNC_FIXED_BYTES; i + 3 <= len; i += 3) {   /* partial descriptor ignored */
		struct iap2_session_descriptor *d;
		if (s->session_count == IAP2_LINK_MAX_SESSIONS)
			break;
		d = &s->sessions[s->session_count++];
		d->id = b[i];
		d->type = b[i + 1];
		d->version = b[i + 2];
	}
	return 0;
}
