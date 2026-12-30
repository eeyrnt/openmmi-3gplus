#ifndef CPL_IAP2_LINK_PACKET_H
#define CPL_IAP2_LINK_PACKET_H
/*
 * iAP2 link packet format and SYN handshake payload. The on-wire layer that
 * carries CSM frames (iap2_wire.h) between the iPhone and the accessory.
 * Ported from wdijahah/bmw-cic-mmi cpl/src/iap2/iap2_link.{c,h} (GPL-3.0):
 * just the pure codec, not the driving state machine (sessions, window,
 * retransmit, timers) that sits on top of it.
 *
 *   FF 5A | u16 length | control | seq | ack | session id | header checksum
 *         | payload ... | payload checksum           (payload only if any)
 *
 * `length` covers the whole packet. Each checksum makes the bytes it covers
 * sum to zero mod 256: the header checksum covers the first 8 bytes, the
 * payload checksum the payload. Bring-up marker: FF 55 02 00 EE 10.
 */
#include <stddef.h>
#include <stdint.h>

#define IAP2_LINK_HEADER_BYTES     9
#define IAP2_LINK_MAX_PACKET_BYTES 65535
#define IAP2_LINK_MAX_PAYLOAD_BYTES 65525

#define IAP2_CTL_SYN 0x80
#define IAP2_CTL_ACK 0x40
#define IAP2_CTL_EAK 0x20
#define IAP2_CTL_RST 0x10

#define IAP2_SESSION_CONTROL       10   /* type 0 */
#define IAP2_SESSION_EA            11   /* type 2 */
#define IAP2_SESSION_FILE_TRANSFER 12   /* type 1 */
#define IAP2_LINK_MAX_SESSIONS     8

extern const uint8_t IAP2_LINK_MARKER[6];

/* Sum that makes `bytes` + the returned value ≡ 0 (mod 256). */
uint8_t iap2_link_checksum(const uint8_t *bytes, size_t len);

struct iap2_lpacket {
	uint8_t        control;
	uint8_t        seq;
	uint8_t        ack;
	uint8_t        session;
	const uint8_t *payload;   /* NULL if none; points into the parsed buffer */
	size_t         payload_len;
};

/* Encode one packet into `out`. Returns its length, or 0 if it does not fit or
 * the payload is too large. */
size_t iap2_lpacket_encode(const struct iap2_lpacket *p, uint8_t *out, size_t out_size);

/* Parse one packet from the front of `buf`. Returns bytes consumed (>0), 0 if
 * more bytes are needed to complete the packet, or -1 on a framing or checksum
 * error. `out->payload` points into `buf`. */
long iap2_lpacket_parse(const uint8_t *buf, size_t len, struct iap2_lpacket *out);

struct iap2_session_descriptor { uint8_t id, type, version; };

/* SYN payload: 01 | maxOutgoing | u16 maxLength | u16 retransmit timeout
 * | u16 ack timeout | maxRetransmissions | maxAcks | 3 bytes per session. */
struct iap2_sync_payload {
	int max_outgoing;
	int max_length;
	int retransmission_timeout_ms;
	int ack_timeout_ms;
	int max_retransmissions;
	int max_acks;
	struct iap2_session_descriptor sessions[IAP2_LINK_MAX_SESSIONS];
	int session_count;
};

size_t iap2_sync_encode(const struct iap2_sync_payload *s, uint8_t *out, size_t out_size);
/* 0, or -1 if shorter than 10 bytes or the version byte is not 1. */
int iap2_sync_decode(const uint8_t *bytes, size_t len, struct iap2_sync_payload *s);

#endif /* CPL_IAP2_LINK_PACKET_H */
