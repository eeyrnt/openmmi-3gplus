#ifndef CPL_IAP2_LINK_H
#define CPL_IAP2_LINK_H
/*
 * iAP2 link driving engine: a pure state machine, bytes in and bytes out, with
 * no I/O and no clock of its own. Ported from wdijahah/bmw-cic-mmi
 * cpl/src/iap2/iap2_link.c (GPL-3.0), which ports DiPlay's Iap2LinkEngine.
 * The packet and SYN codec it rides on is in iap2_link_packet.h.
 *
 * Drive it: start() sends the marker (and, as initiator, the SYN); feed() takes
 * received bytes; take_output() hands back bytes to write to USB; poll_event()
 * yields link-up/down and in-order session payloads; advance_time() runs the
 * marker/SYN resend, delayed-ack and retransmit timers. send() queues a session
 * payload. The thread that pumps all this over USB lives above this file.
 */
#include "iap2_link_packet.h"

#define IAP2_LINK_INITIAL_SEQUENCE 99

struct iap2_link_config {
	int    max_outgoing;
	int    max_outgoing_delta;
	int    ack_timeout_ms;
	int    zero_ack;               /* 1 = lossless transport (USB): no acks/retransmit */
	int    control_session_version;
	int    max_queued_packets;
	int    max_out_of_order_packets;
	size_t max_pending_output_bytes;
	int    max_pending_events;
};

/* Bluetooth RFCOMM: window 4, acks + retransmission on. */
extern const struct iap2_link_config IAP2_LINK_CONFIG_WIRELESS;
/* USB and the AirPlay iAP tunnel: window 4, zero-ack. */
extern const struct iap2_link_config IAP2_LINK_CONFIG_WIRED;

enum iap2_link_state {
	IAP2_LINK_IDLE,
	IAP2_LINK_DETECTING,
	IAP2_LINK_NEGOTIATING,
	IAP2_LINK_NORMAL,
	IAP2_LINK_DEAD
};

enum iap2_link_event_type {
	IAP2_EVENT_NONE,
	IAP2_EVENT_WRITABLE, /* value: 1 link ready / window open, 0 window full */
	IAP2_EVENT_SESSION,  /* in-order payload for session_id */
	IAP2_EVENT_DEAD      /* reason, or NULL for a plain end of stream */
};

struct iap2_link_event {
	enum iap2_link_event_type type;
	int         value;
	int         session_id;
	uint8_t    *bytes;   /* owned by the receiver of the event: free() it */
	size_t      len;
	const char *reason;
};

struct iap2_link_engine;

struct iap2_link_engine *iap2_link_engine_new(const struct iap2_link_config *config);
void iap2_link_engine_free(struct iap2_link_engine *e);

void iap2_link_start(struct iap2_link_engine *e, int initiator, int64_t now_ms);
void iap2_link_feed(struct iap2_link_engine *e, const uint8_t *bytes, size_t len, int64_t now_ms);
void iap2_link_feed_eof(struct iap2_link_engine *e);
void iap2_link_advance_time(struct iap2_link_engine *e, int64_t now_ms);
int64_t iap2_link_next_deadline(const struct iap2_link_engine *e);
int iap2_link_send(struct iap2_link_engine *e, int session_id, const uint8_t *bytes, size_t len,
                   int64_t now_ms);

const uint8_t *iap2_link_take_output(struct iap2_link_engine *e, size_t *len);
int iap2_link_poll_event(struct iap2_link_engine *e, struct iap2_link_event *event);

enum iap2_link_state iap2_link_state(const struct iap2_link_engine *e);
int iap2_link_writable(const struct iap2_link_engine *e);
const struct iap2_sync_payload *iap2_link_peer_sync(const struct iap2_link_engine *e);

typedef void (*iap2_link_trace_cb)(void *user, const char *line);
void iap2_link_set_trace(struct iap2_link_engine *e, iap2_link_trace_cb cb, void *user);

#endif /* CPL_IAP2_LINK_H */
