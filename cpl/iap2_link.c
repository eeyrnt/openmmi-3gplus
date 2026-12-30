/*
 * iAP2 link engine. See iap2_link.h. Port of DiPlay's Iap2LinkEngine via
 * wdijahah/bmw-cic-mmi cpl/src/iap2/iap2_link.c (GPL-3.0); function names follow
 * the Kotlin so the two read side by side. Behaviour kept on purpose is marked
 * "as DiPlay". The packet/SYN/checksum codec is in iap2_link_packet.c.
 */
#include "iap2_link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ACK_SLACK 10
#define DEFAULT_MAX_ACKS 3
#define DEFAULT_MAX_RETRANSMISSIONS 4
#define DEFAULT_RETRANSMISSION_TIMEOUT_MS 4000
#define MARKER_RESEND_MS 1000
#define SYNC_RESEND_MS 500
#define SYNC_FIXED_BYTES 10
#define NO_DEADLINE INT64_MAX
#define NO_SEQUENCE (-1)

const struct iap2_link_config IAP2_LINK_CONFIG_WIRELESS = {
	4, 0, 500, 0, 2, 64, 64, 1048576, 256
};
const struct iap2_link_config IAP2_LINK_CONFIG_WIRED = {
	4, 0, 500, 1, 2, 64, 64, 1048576, 256
};

struct header { int length, control, sequence, acknowledgement, session_id; };

struct packet {
	int      sequence;
	int      session_id;
	uint8_t *payload;
	size_t   len;
	int      retransmissions;
	int64_t  deadline_ms;
};

struct packet_list { struct packet **items; int count, cap; };

struct iap2_link_engine {
	struct iap2_link_config config;
	enum iap2_link_state state;
	int writable;

	struct iap2_sync_payload peer_sync;
	int peer_sync_received;

	int sent_sequence;
	int last_sent_acknowledged;
	int last_received_in_order;
	int last_acknowledged_received;
	int accumulated_acks;

	int64_t marker_deadline;
	int64_t sync_deadline;
	int64_t send_ack_deadline;
	int64_t receive_ack_deadline;

	struct packet_list unacknowledged;
	struct packet_list queued;
	struct packet_list out_of_order;

	struct iap2_link_event *events;
	int event_head, event_count;

	uint8_t *output;
	size_t output_len, output_cap;

	uint8_t *receive;
	size_t head, tail;
	struct header awaiting;
	int awaiting_payload;

	iap2_link_trace_cb trace;
	void *trace_user;
};

static const char *control_name(int control)
{
	switch (control) {
	case IAP2_CTL_SYN: return "SYN";
	case IAP2_CTL_SYN | IAP2_CTL_ACK: return "SYN+ACK";
	case IAP2_CTL_ACK: return "ACK";
	case IAP2_CTL_EAK: return "EAK";
	case IAP2_CTL_EAK | IAP2_CTL_ACK: return "EAK+ACK";
	case IAP2_CTL_RST: return "RST";
	default: return "?";
	}
}

static void trace_packet(struct iap2_link_engine *e, const char *direction, int control,
                         int sequence, int acknowledgement, int session_id, int has_payload,
                         size_t len)
{
	char line[112];
	const char *kind;
	if (!e->trace)
		return;
	kind = control == IAP2_CTL_ACK && has_payload ? "DATA" : control_name(control);
	snprintf(line, sizeof line, "%s %s ctl=%02x seq=%d ack=%d session=%d payload=%zu", direction,
	         kind, control, sequence, acknowledgement, session_id, len);
	e->trace(e->trace_user, line);
}

static void trace_text(struct iap2_link_engine *e, const char *text)
{
	if (e->trace)
		e->trace(e->trace_user, text);
}

void iap2_link_set_trace(struct iap2_link_engine *e, iap2_link_trace_cb cb, void *user)
{
	e->trace = cb;
	e->trace_user = user;
}

static int checksum_valid(const uint8_t *bytes, size_t len)
{
	unsigned sum = 0;
	size_t i;
	for (i = 0; i < len; i++)
		sum += bytes[i];
	return (sum & 0xFF) == 0;
}

static int next_sequence(int sequence) { return (sequence + 1) & 0xFF; }

static int sequence_distance(int sequence, int previous)
{
	if (previous == NO_SEQUENCE)
		return 0;
	return (sequence - previous) & 0xFF;
}

static void local_synchronization(const struct iap2_link_engine *e, struct iap2_sync_payload *s)
{
	int zero = e->config.zero_ack;
	memset(s, 0, sizeof *s);
	s->max_outgoing = e->config.max_outgoing;
	s->max_length = IAP2_LINK_MAX_PACKET_BYTES;
	s->retransmission_timeout_ms = zero ? 0 : DEFAULT_RETRANSMISSION_TIMEOUT_MS;
	s->ack_timeout_ms = zero ? 0 : e->config.ack_timeout_ms;
	s->max_retransmissions = zero ? 0 : DEFAULT_MAX_RETRANSMISSIONS;
	s->max_acks = zero ? 0 : DEFAULT_MAX_ACKS;
	s->sessions[0] = (struct iap2_session_descriptor){IAP2_SESSION_CONTROL, 0,
	                                                   (uint8_t)e->config.control_session_version};
	s->sessions[1] = (struct iap2_session_descriptor){IAP2_SESSION_EA, 2, 1};
	s->sessions[2] = (struct iap2_session_descriptor){IAP2_SESSION_FILE_TRANSFER, 1, 2};
	s->session_count = 3;
}

static void packet_free(struct packet *p)
{
	if (p) { free(p->payload); free(p); }
}

static struct packet *packet_new(int sequence, int session_id, const uint8_t *payload, size_t len)
{
	struct packet *p = calloc(1, sizeof *p);
	if (!p)
		return NULL;
	p->payload = malloc(len ? len : 1);
	if (!p->payload) { free(p); return NULL; }
	if (len)
		memcpy(p->payload, payload, len);
	p->len = len;
	p->sequence = sequence;
	p->session_id = session_id;
	return p;
}

static int list_add(struct packet_list *l, struct packet *p)
{
	if (l->count == l->cap) {
		int cap = l->cap ? l->cap * 2 : 8;
		struct packet **grown = realloc(l->items, (size_t)cap * sizeof *grown);
		if (!grown)
			return -1;
		l->items = grown;
		l->cap = cap;
	}
	l->items[l->count++] = p;
	return 0;
}

static struct packet *list_remove_first(struct packet_list *l)
{
	struct packet *p;
	if (l->count == 0)
		return NULL;
	p = l->items[0];
	l->count--;
	memmove(l->items, l->items + 1, (size_t)l->count * sizeof *l->items);
	return p;
}

static void list_clear(struct packet_list *l)
{
	int i;
	for (i = 0; i < l->count; i++)
		packet_free(l->items[i]);
	free(l->items);
	memset(l, 0, sizeof *l);
}

static void events_clear(struct iap2_link_engine *e)
{
	int i;
	for (i = 0; i < e->event_count; i++)
		free(e->events[(e->event_head + i) % e->config.max_pending_events].bytes);
	e->event_head = e->event_count = 0;
}

static void die(struct iap2_link_engine *e, const char *reason)
{
	if (e->state == IAP2_LINK_DEAD)
		return;
	e->marker_deadline = e->sync_deadline = NO_DEADLINE;
	e->send_ack_deadline = e->receive_ack_deadline = NO_DEADLINE;
	e->state = IAP2_LINK_DEAD;
	e->writable = 0;
	e->output_len = 0;
	events_clear(e);
	e->events[0] = (struct iap2_link_event){.type = IAP2_EVENT_DEAD, .reason = reason};
	e->event_count = 1;
}

static void enqueue_event(struct iap2_link_engine *e, struct iap2_link_event event)
{
	if (e->state == IAP2_LINK_DEAD) { free(event.bytes); return; }
	if (e->event_count >= e->config.max_pending_events) {
		free(event.bytes);
		die(e, "iAP2 pending event limit exceeded");
		return;
	}
	e->events[(e->event_head + e->event_count) % e->config.max_pending_events] = event;
	e->event_count++;
}

static void set_writable(struct iap2_link_engine *e, int value)
{
	if (e->writable == value)
		return;
	e->writable = value;
	enqueue_event(e, (struct iap2_link_event){.type = IAP2_EVENT_WRITABLE, .value = value});
}

static int append_output(struct iap2_link_engine *e, const uint8_t *bytes, size_t len)
{
	if (e->state == IAP2_LINK_DEAD)
		return 0;
	if (len > e->config.max_pending_output_bytes - e->output_len) {
		die(e, "iAP2 pending output limit exceeded");
		return 0;
	}
	if (e->output_len + len > e->output_cap) {
		size_t cap = e->output_cap ? e->output_cap * 2 : 1024;
		uint8_t *grown;
		while (cap < e->output_len + len)
			cap *= 2;
		grown = realloc(e->output, cap);
		if (!grown) { die(e, "iAP2 out of memory"); return 0; }
		e->output = grown;
		e->output_cap = cap;
	}
	memcpy(e->output + e->output_len, bytes, len);
	e->output_len += len;
	return 1;
}

static void write_packet(struct iap2_link_engine *e, const uint8_t *payload, size_t len,
                         int has_payload, int sequence, int control, int session_id)
{
	size_t length;
	uint8_t header[IAP2_LINK_HEADER_BYTES];
	uint8_t checksum;
	if (e->state == IAP2_LINK_DEAD)
		return;
	e->accumulated_acks = 0;
	trace_packet(e, "tx", control, sequence, e->last_received_in_order, session_id, has_payload, len);
	length = has_payload ? len + IAP2_LINK_HEADER_BYTES + 1 : IAP2_LINK_HEADER_BYTES;
	header[0] = 0xFF;
	header[1] = 0x5A;
	header[2] = (uint8_t)(length >> 8);
	header[3] = (uint8_t)length;
	header[4] = (uint8_t)control;
	header[5] = (uint8_t)sequence;
	header[6] = (uint8_t)e->last_received_in_order;   /* cumulative ack on every packet */
	header[7] = (uint8_t)session_id;
	header[8] = iap2_link_checksum(header, 8);
	if (!append_output(e, header, sizeof header) || !has_payload)
		return;
	checksum = iap2_link_checksum(payload, len);
	if (append_output(e, payload, len))
		append_output(e, &checksum, 1);
}

static void send_synchronization(struct iap2_link_engine *e)
{
	struct iap2_sync_payload local;
	uint8_t bytes[SYNC_FIXED_BYTES + IAP2_LINK_MAX_SESSIONS * 3];
	size_t len;
	local_synchronization(e, &local);
	len = iap2_sync_encode(&local, bytes, sizeof bytes);
	write_packet(e, bytes, len, 1, e->sent_sequence, IAP2_CTL_SYN, 0);
}

static void send_acknowledgement(struct iap2_link_engine *e)
{
	write_packet(e, NULL, 0, 0, e->sent_sequence, IAP2_CTL_ACK, 0);
}

static void send_extended_acknowledgement(struct iap2_link_engine *e, const uint8_t *missing,
                                          size_t count)
{
	write_packet(e, missing, count, 1, e->sent_sequence, IAP2_CTL_EAK, 0);
}

static void send_data(struct iap2_link_engine *e, const struct packet *p)
{
	write_packet(e, p->payload, p->len, 1, p->sequence, IAP2_CTL_ACK, p->session_id);
}

static int peer_limits_usable(const struct iap2_link_engine *e)
{
	return e->peer_sync.max_length > 10;
}

static int peer_payload_acceptable(const struct iap2_link_engine *e, size_t len)
{
	return peer_limits_usable(e) && len <= (size_t)(e->peer_sync.max_length - 10);
}

static void send_packet(struct iap2_link_engine *e, struct packet *p, int64_t now)
{
	if (e->state == IAP2_LINK_NORMAL &&
	    sequence_distance(e->sent_sequence, e->last_sent_acknowledged) <= e->peer_sync.max_outgoing) {
		e->sent_sequence = next_sequence(e->sent_sequence);
		p->sequence = e->sent_sequence;
		p->retransmissions = 0;
		p->deadline_ms = now + e->peer_sync.retransmission_timeout_ms;
		e->send_ack_deadline = NO_DEADLINE;
		send_data(e, p);
		e->last_acknowledged_received = e->last_received_in_order;
		if (e->peer_sync.max_retransmissions > 0) {
			if (list_add(&e->unacknowledged, p) != 0) {
				packet_free(p);
				die(e, "iAP2 out of memory");
				return;
			}
			e->receive_ack_deadline = p->deadline_ms;
		} else {
			e->last_sent_acknowledged = e->sent_sequence;   /* zero-ack: nothing will ack it */
			packet_free(p);
		}
		return;
	}
	if (e->queued.count >= e->config.max_queued_packets || list_add(&e->queued, p) != 0) {
		packet_free(p);
		die(e, "iAP2 outbound queue limit exceeded");
		return;
	}
	set_writable(e, 0);
}

static void retransmit_due_packet(struct iap2_link_engine *e, int64_t now)
{
	struct packet *due;
	int64_t next = NO_DEADLINE;
	int i;
	if (e->state != IAP2_LINK_NORMAL || e->unacknowledged.count == 0)
		return;
	due = e->unacknowledged.items[0];
	for (i = 1; i < e->unacknowledged.count; i++)
		if (e->unacknowledged.items[i]->deadline_ms < due->deadline_ms)
			due = e->unacknowledged.items[i];
	for (i = 0; i < e->unacknowledged.count; i++) {
		struct packet *other = e->unacknowledged.items[i];
		if (other != due && other->deadline_ms < next)
			next = other->deadline_ms;
	}
	due->deadline_ms = now + e->peer_sync.retransmission_timeout_ms;
	due->retransmissions++;
	if (due->retransmissions == e->peer_sync.max_retransmissions) {
		die(e, "iAP2 packet was not acknowledged");
		return;
	}
	send_data(e, due);
	e->receive_ack_deadline = next != NO_DEADLINE ? next : due->deadline_ms;
}

static void enter_negotiating(struct iap2_link_engine *e, int64_t now)
{
	e->state = IAP2_LINK_NEGOTIATING;
	e->marker_deadline = NO_DEADLINE;
	send_synchronization(e);
	if (e->state != IAP2_LINK_DEAD)
		e->sync_deadline = now + SYNC_RESEND_MS;
}

static void handle_synchronization(struct iap2_link_engine *e, const struct iap2_sync_payload *sync,
                                   int sequence)
{
	if (e->state != IAP2_LINK_NEGOTIATING)
		return;
	e->peer_sync = *sync;
	e->peer_sync_received = 1;
	e->last_received_in_order = sequence;
	e->last_acknowledged_received = sequence;
	send_acknowledgement(e);
}

static void handle_acknowledgement(struct iap2_link_engine *e, int acknowledgement, int64_t now)
{
	if (e->state == IAP2_LINK_NEGOTIATING) {
		int usable = e->peer_sync_received && peer_limits_usable(e);
		int i;
		for (i = 0; usable && i < e->queued.count; i++)
			usable = peer_payload_acceptable(e, e->queued.items[i]->len);
		if (!usable) {
			die(e, "peer iAP2 maxLength cannot carry pending control packets");
			return;
		}
		e->state = IAP2_LINK_NORMAL;
		e->sync_deadline = NO_DEADLINE;
		set_writable(e, 1);
	}
	e->last_sent_acknowledged = acknowledgement;
	for (;;) {
		struct packet *first;
		int distance;
		if (e->unacknowledged.count == 0) {
			e->receive_ack_deadline = NO_DEADLINE;
			break;
		}
		first = e->unacknowledged.items[0];
		distance = sequence_distance(first->sequence, e->last_sent_acknowledged);
		if (distance > 0 && distance <= e->peer_sync.max_acks + ACK_SLACK) {
			e->receive_ack_deadline = first->deadline_ms;
			break;
		}
		packet_free(list_remove_first(&e->unacknowledged));
	}
	while (sequence_distance(e->sent_sequence, e->last_sent_acknowledged) < e->peer_sync.max_outgoing) {
		struct packet *p = list_remove_first(&e->queued);
		if (!p)
			break;
		send_packet(e, p, now);
		set_writable(e, 1);
	}
}

static void handle_extended_acknowledgement(struct iap2_link_engine *e, const uint8_t *missing,
                                            size_t count)
{
	int i;
	if (e->state != IAP2_LINK_NORMAL)
		return;
	for (i = 0; i < e->unacknowledged.count; i++) {
		struct packet *p = e->unacknowledged.items[i];
		size_t m;
		for (m = 0; m < count; m++) {
			if (missing[m] != p->sequence)
				continue;
			p->retransmissions++;
			if (p->retransmissions == e->peer_sync.max_retransmissions) {
				die(e, "iAP2 packet was not acknowledged");
				return;
			}
			send_data(e, p);
			e->send_ack_deadline = NO_DEADLINE;
			e->receive_ack_deadline = p->deadline_ms;
			break;
		}
	}
}

static void handle_data(struct iap2_link_engine *e, struct packet *p, int64_t now)
{
	int distance = sequence_distance(p->sequence, e->last_received_in_order);
	struct packet_list *ooo;
	int i, threshold;
	if (distance == 0 || distance > e->peer_sync.max_outgoing + ACK_SLACK) {
		packet_free(p);
		send_acknowledgement(e);
		return;
	}
	for (i = 0; i < e->out_of_order.count; i++) {
		if (e->out_of_order.items[i]->sequence == p->sequence) {
			packet_free(p);
			return;
		}
	}
	if (e->out_of_order.count >= e->config.max_out_of_order_packets ||
	    list_add(&e->out_of_order, p) != 0) {
		packet_free(p);
		die(e, "iAP2 out-of-order packet limit exceeded");
		return;
	}
	if (distance > 1) {
		uint8_t missing[256];
		size_t count = 0;
		int sequence = e->last_received_in_order;
		if (distance < e->peer_sync.max_outgoing)
			return;
		while (sequence_distance(p->sequence, sequence) > 1) {
			sequence = next_sequence(sequence);
			missing[count++] = (uint8_t)sequence;
		}
		e->send_ack_deadline = NO_DEADLINE;
		send_extended_acknowledgement(e, missing, count);
		return;
	}

	ooo = &e->out_of_order;
	for (i = 1; i < ooo->count; i++) {
		struct packet *key = ooo->items[i];
		int key_distance = sequence_distance(key->sequence, e->last_received_in_order);
		int j = i - 1;
		while (j >= 0 &&
		       sequence_distance(ooo->items[j]->sequence, e->last_received_in_order) > key_distance) {
			ooo->items[j + 1] = ooo->items[j];
			j--;
		}
		ooo->items[j + 1] = key;
	}
	while (ooo->count > 0 &&
	       sequence_distance(ooo->items[0]->sequence, e->last_received_in_order) == 1) {
		struct packet *next = list_remove_first(ooo);
		struct iap2_link_event event = {.type = IAP2_EVENT_SESSION,
		                                .session_id = next->session_id,
		                                .bytes = next->payload,
		                                .len = next->len};
		e->last_received_in_order = next->sequence;
		next->payload = NULL;
		packet_free(next);
		enqueue_event(e, event);
	}
	if (e->peer_sync.max_acks == 0)
		return;
	threshold = e->peer_sync.max_outgoing - e->config.max_outgoing_delta;
	if (threshold < 1)
		threshold = 1;
	if (sequence_distance(e->last_received_in_order, e->last_acknowledged_received) >= threshold) {
		e->send_ack_deadline = NO_DEADLINE;
		e->last_acknowledged_received = e->last_received_in_order;
		send_acknowledgement(e);
		return;
	}
	e->send_ack_deadline = now + e->peer_sync.ack_timeout_ms;
}

static void process_frame(struct iap2_link_engine *e, const struct header *h,
                          const uint8_t *payload, size_t len, int has_payload, int64_t now)
{
	trace_packet(e, "rx", h->control, h->sequence, h->acknowledgement, h->session_id, has_payload, len);
	if (h->control & IAP2_CTL_RST) {
		die(e, "peer sent iAP2 reset");
		return;
	}
	if (h->control & IAP2_CTL_SYN) {
		struct iap2_sync_payload sync;
		if (iap2_sync_decode(payload, has_payload ? len : 0, &sync) == 0)
			handle_synchronization(e, &sync, h->sequence);
	}
	if (h->control & IAP2_CTL_ACK) {
		e->accumulated_acks++;
		handle_acknowledgement(e, h->acknowledgement, now);
	}
	if ((h->control & IAP2_CTL_EAK) && has_payload)
		handle_extended_acknowledgement(e, payload, len);
	if ((h->control & ~IAP2_CTL_ACK) == 0 && has_payload && e->state != IAP2_LINK_DEAD) {
		struct packet *p = packet_new(h->sequence, h->session_id, payload, len);
		if (!p) { die(e, "iAP2 out of memory"); return; }
		handle_data(e, p, now);
	}
	if (e->peer_sync.max_acks <= 0 || e->accumulated_acks < e->peer_sync.max_acks)
		return;
	e->accumulated_acks = 0;
	e->last_acknowledged_received = e->last_received_in_order;
	send_acknowledgement(e);
}

static void receive_discard(struct iap2_link_engine *e, size_t count)
{
	e->head += count;
	if (e->head == e->tail)
		e->head = e->tail = 0;
}

static int parse_available(struct iap2_link_engine *e, int64_t now)
{
	size_t size;
	const uint8_t *p;
	int skipped;
	if (e->state == IAP2_LINK_DEAD)
		return 0;
	size = e->tail - e->head;
	p = e->receive + e->head;

	if (e->state == IAP2_LINK_DETECTING) {
		if (size < sizeof IAP2_LINK_MARKER)
			return 0;
		if (memcmp(p, IAP2_LINK_MARKER, sizeof IAP2_LINK_MARKER) != 0) {
			die(e, "iAP2 marker was not received");
			return 0;
		}
		receive_discard(e, sizeof IAP2_LINK_MARKER);
		trace_text(e, "rx marker");
		enter_negotiating(e, now);
		return 1;
	}

	if (e->awaiting_payload) {
		size_t length = (size_t)e->awaiting.length - IAP2_LINK_HEADER_BYTES;
		if (size < length)
			return 0;
		e->awaiting_payload = 0;
		if (checksum_valid(p, length))
			process_frame(e, &e->awaiting, p, length - 1, 1, now);
		else
			trace_text(e, "rx dropped: bad payload checksum");
		if (e->state != IAP2_LINK_DEAD)
			receive_discard(e, length);
		return 1;
	}

	skipped = 0;
	while (e->tail - e->head >= 2 &&
	       !(e->receive[e->head] == 0xFF && e->receive[e->head + 1] == 0x5A)) {
		receive_discard(e, 1);
		skipped = 1;
	}
	if (e->tail - e->head < IAP2_LINK_HEADER_BYTES)
		return skipped;
	p = e->receive + e->head;
	if (checksum_valid(p, IAP2_LINK_HEADER_BYTES)) {
		struct header h = {.length = (p[2] << 8) | p[3], .control = p[4], .sequence = p[5],
		                   .acknowledgement = p[6], .session_id = p[7]};
		if (h.length == IAP2_LINK_HEADER_BYTES) {
			process_frame(e, &h, NULL, 0, 0, now);
		} else if (h.length > IAP2_LINK_HEADER_BYTES) {
			e->awaiting = h;
			e->awaiting_payload = 1;
		}
	} else {
		trace_text(e, "rx dropped: bad header checksum");
	}
	if (e->state != IAP2_LINK_DEAD)
		receive_discard(e, IAP2_LINK_HEADER_BYTES);
	return 1;
}

struct iap2_link_engine *iap2_link_engine_new(const struct iap2_link_config *config)
{
	struct iap2_link_engine *e = calloc(1, sizeof *e);
	if (!e)
		return NULL;
	e->config = *config;
	e->events = calloc((size_t)config->max_pending_events, sizeof *e->events);
	e->receive = malloc(IAP2_LINK_MAX_PACKET_BYTES);
	if (!e->events || !e->receive) {
		iap2_link_engine_free(e);
		return NULL;
	}
	e->state = IAP2_LINK_IDLE;
	local_synchronization(e, &e->peer_sync);
	e->sent_sequence = IAP2_LINK_INITIAL_SEQUENCE;
	e->last_sent_acknowledged = NO_SEQUENCE;
	e->last_acknowledged_received = NO_SEQUENCE;
	e->marker_deadline = e->sync_deadline = NO_DEADLINE;
	e->send_ack_deadline = e->receive_ack_deadline = NO_DEADLINE;
	return e;
}

void iap2_link_engine_free(struct iap2_link_engine *e)
{
	if (!e)
		return;
	list_clear(&e->unacknowledged);
	list_clear(&e->queued);
	list_clear(&e->out_of_order);
	if (e->events)
		events_clear(e);
	free(e->events);
	free(e->output);
	free(e->receive);
	free(e);
}

void iap2_link_start(struct iap2_link_engine *e, int initiator, int64_t now)
{
	if (e->state != IAP2_LINK_IDLE)
		return;
	e->state = IAP2_LINK_DETECTING;
	if (!append_output(e, IAP2_LINK_MARKER, sizeof IAP2_LINK_MARKER))
		return;
	trace_text(e, "tx marker");
	e->marker_deadline = now + MARKER_RESEND_MS;
	if (initiator && e->state != IAP2_LINK_DEAD)
		enter_negotiating(e, now);
}

void iap2_link_feed(struct iap2_link_engine *e, const uint8_t *bytes, size_t len, int64_t now)
{
	size_t fed = 0;
	if (e->state == IAP2_LINK_DEAD || len == 0)
		return;
	while (fed < len && e->state != IAP2_LINK_DEAD) {
		size_t room, take;
		if (e->head > 0) {
			memmove(e->receive, e->receive + e->head, e->tail - e->head);
			e->tail -= e->head;
			e->head = 0;
		}
		room = IAP2_LINK_MAX_PACKET_BYTES - e->tail;
		if (room == 0) {
			if (!parse_available(e, now)) {
				die(e, "iAP2 inbound frame exceeds 65535 bytes");
				return;
			}
			continue;
		}
		take = len - fed < room ? len - fed : room;
		memcpy(e->receive + e->tail, bytes + fed, take);
		e->tail += take;
		fed += take;
		while (parse_available(e, now) && e->state != IAP2_LINK_DEAD)
			;
	}
}

void iap2_link_feed_eof(struct iap2_link_engine *e) { die(e, NULL); }

int64_t iap2_link_next_deadline(const struct iap2_link_engine *e)
{
	int64_t next = e->marker_deadline;
	if (e->sync_deadline < next) next = e->sync_deadline;
	if (e->send_ack_deadline < next) next = e->send_ack_deadline;
	if (e->receive_ack_deadline < next) next = e->receive_ack_deadline;
	return next;
}

void iap2_link_advance_time(struct iap2_link_engine *e, int64_t now)
{
	while (e->state != IAP2_LINK_DEAD && iap2_link_next_deadline(e) <= now) {
		if (e->marker_deadline <= now) {
			e->marker_deadline = NO_DEADLINE;
			if (e->state == IAP2_LINK_DETECTING &&
			    append_output(e, IAP2_LINK_MARKER, sizeof IAP2_LINK_MARKER)) {
				trace_text(e, "tx marker (resend)");
				e->marker_deadline = now + MARKER_RESEND_MS;
			}
		} else if (e->sync_deadline <= now) {
			e->sync_deadline = NO_DEADLINE;
			if (e->state == IAP2_LINK_NEGOTIATING) {
				send_synchronization(e);
				if (e->state != IAP2_LINK_DEAD)
					e->sync_deadline = now + SYNC_RESEND_MS;
			}
		} else if (e->send_ack_deadline <= now) {
			e->send_ack_deadline = NO_DEADLINE;
			if (e->state == IAP2_LINK_NORMAL) {
				e->last_acknowledged_received = e->last_received_in_order;
				send_acknowledgement(e);
			}
		} else if (e->receive_ack_deadline <= now) {
			e->receive_ack_deadline = NO_DEADLINE;
			retransmit_due_packet(e, now);
		}
	}
}

int iap2_link_send(struct iap2_link_engine *e, int session_id, const uint8_t *bytes, size_t len,
                   int64_t now)
{
	struct packet *p;
	if (session_id < 0 || session_id > 255 || len > IAP2_LINK_MAX_PAYLOAD_BYTES)
		return -1;
	if ((e->peer_sync_received || e->state == IAP2_LINK_NORMAL) && !peer_payload_acceptable(e, len))
		return -1;
	if (e->state == IAP2_LINK_DEAD)
		return 0;
	p = packet_new(0, session_id, bytes, len);
	if (!p) { die(e, "iAP2 out of memory"); return 0; }
	send_packet(e, p, now);
	return 0;
}

const uint8_t *iap2_link_take_output(struct iap2_link_engine *e, size_t *len)
{
	*len = e->output_len;
	e->output_len = 0;
	return e->output;
}

int iap2_link_poll_event(struct iap2_link_engine *e, struct iap2_link_event *event)
{
	if (e->event_count == 0)
		return 0;
	*event = e->events[e->event_head];
	e->events[e->event_head].bytes = NULL;
	e->event_head = (e->event_head + 1) % e->config.max_pending_events;
	e->event_count--;
	return 1;
}

enum iap2_link_state iap2_link_state(const struct iap2_link_engine *e) { return e->state; }
int iap2_link_writable(const struct iap2_link_engine *e) { return e->writable; }
const struct iap2_sync_payload *iap2_link_peer_sync(const struct iap2_link_engine *e)
{
	return &e->peer_sync;
}
