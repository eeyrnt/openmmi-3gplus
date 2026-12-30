/* The iAP2 accessory as one driven unit. See iap2_accessory.h. */
#include "iap2_accessory.h"
#include "iap2_link.h"
#include "iap2_wire.h"

#include <stdlib.h>

struct cpl_accessory {
	struct iap2_link_engine *link;
	struct cpl_client        client;
	struct iap2_deframer     control;   /* reassembles CSM frames on the control session */
	int64_t                  now_ms;    /* current time, for sends made inside a pump */
	int                      identified;    /* identification sent */
	int                      subscribed;    /* Start*Updates sent */
	int                      dead;
};

struct cpl_accessory *cpl_accessory_new(const struct iap2_wired_config *config,
                                        const struct cpl_mfi *mfi)
{
	struct cpl_accessory *a = calloc(1, sizeof *a);
	if (!a)
		return NULL;
	a->link = iap2_link_engine_new(&IAP2_LINK_CONFIG_WIRED);
	if (!a->link) { free(a); return NULL; }
	cpl_client_init(&a->client, config, mfi);
	iap2_deframer_init(&a->control);
	return a;
}

void cpl_accessory_free(struct cpl_accessory *a)
{
	if (!a)
		return;
	iap2_deframer_free(&a->control);
	iap2_link_engine_free(a->link);
	free(a);
}

/* Queue the Start*Updates subscriptions on the control session, once. */
static void send_subscriptions(struct cpl_accessory *a)
{
	int i;
	for (i = 0; i < IAP2_SUBSCRIPTION_COUNT; i++) {
		size_t len;
		uint8_t *frame = cpl_client_subscription_frame(&a->client, i, &len);
		if (!frame)
			continue;
		iap2_link_send(a->link, IAP2_SESSION_CONTROL, frame, len, a->now_ms);
		free(frame);
	}
	a->subscribed = 1;
}

/* One received control-session message: dispatch, queue any reply, and fire the
 * subscriptions the first time authentication succeeds. */
static void on_control_frame(void *user, uint16_t id, const uint8_t *body, size_t len)
{
	struct cpl_accessory *a = user;
	uint8_t *reply;
	size_t reply_len;
	enum cpl_client_action act = cpl_client_handle(&a->client, id, body, len, &reply, &reply_len);

	if (reply) {
		iap2_link_send(a->link, IAP2_SESSION_CONTROL, reply, reply_len, a->now_ms);
		free(reply);
	}
	if (act == CPL_ACT_AUTH_SUCCEEDED && !a->subscribed)
		send_subscriptions(a);
}

/* Drain link events: send identification on link-up, hand control payloads to
 * the deframer, note death. Call after anything that advances the link. */
static void pump(struct cpl_accessory *a)
{
	struct iap2_link_event ev;
	while (iap2_link_poll_event(a->link, &ev)) {
		switch (ev.type) {
		case IAP2_EVENT_WRITABLE:
			if (ev.value && !a->identified) {
				size_t len;
				uint8_t *frame = cpl_client_identification_frame(&a->client, &len);
				if (frame) {
					iap2_link_send(a->link, IAP2_SESSION_CONTROL, frame, len, a->now_ms);
					free(frame);
					a->identified = 1;
				}
			}
			break;
		case IAP2_EVENT_SESSION:
			if (ev.session_id == IAP2_SESSION_CONTROL)
				iap2_deframer_feed(&a->control, ev.bytes, ev.len, on_control_frame, a);
			free(ev.bytes);
			break;
		case IAP2_EVENT_DEAD:
			a->dead = 1;
			free(ev.bytes);
			break;
		default:
			free(ev.bytes);
			break;
		}
	}
}

void cpl_accessory_start(struct cpl_accessory *a, int64_t now_ms)
{
	a->now_ms = now_ms;
	iap2_link_start(a->link, 1 /* initiator: the accessory speaks first */, now_ms);
	pump(a);
}

void cpl_accessory_feed(struct cpl_accessory *a, const uint8_t *bytes, size_t len, int64_t now_ms)
{
	a->now_ms = now_ms;
	iap2_link_feed(a->link, bytes, len, now_ms);
	pump(a);
}

void cpl_accessory_advance_time(struct cpl_accessory *a, int64_t now_ms)
{
	a->now_ms = now_ms;
	iap2_link_advance_time(a->link, now_ms);
	pump(a);
}

int64_t cpl_accessory_next_deadline(const struct cpl_accessory *a)
{
	return iap2_link_next_deadline(a->link);
}

const uint8_t *cpl_accessory_take_output(struct cpl_accessory *a, size_t *len)
{
	return iap2_link_take_output(a->link, len);
}

enum cpl_client_state cpl_accessory_state(const struct cpl_accessory *a)
{
	return a->client.state;
}

int cpl_accessory_link_dead(const struct cpl_accessory *a)
{
	return a->dead;
}
