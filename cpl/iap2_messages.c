/* Wired CarPlay control-session messages. See iap2_messages.h. Ported from
 * bmw-cic-mmi cpl/src/iap2/iap2_messages.c (GPL-3.0), wired subset. */
#include "iap2_messages.h"

#include <string.h>

const uint16_t IAP2_WIRED_MESSAGES_SENT[] = {
	IAP2_MSG_AUTHENTICATION_CERTIFICATE, IAP2_MSG_AUTHENTICATION_RESPONSE,
	IAP2_MSG_START_NOW_PLAYING_UPDATES, IAP2_MSG_STOP_NOW_PLAYING_UPDATES,
	IAP2_MSG_START_ROUTE_GUIDANCE_UPDATES, IAP2_MSG_STOP_ROUTE_GUIDANCE_UPDATES,
	IAP2_MSG_START_POWER_UPDATES, IAP2_MSG_STOP_POWER_UPDATES,
	IAP2_MSG_START_COMMUNICATIONS_UPDATES, IAP2_MSG_STOP_COMMUNICATIONS_UPDATES,
	IAP2_MSG_START_CALL_STATE_UPDATES, IAP2_MSG_STOP_CALL_STATE_UPDATES,
	IAP2_MSG_POWER_SOURCE_UPDATE, IAP2_MSG_CARPLAY_START_SESSION
};
const size_t IAP2_WIRED_MESSAGES_SENT_COUNT =
	sizeof IAP2_WIRED_MESSAGES_SENT / sizeof IAP2_WIRED_MESSAGES_SENT[0];

const uint16_t IAP2_WIRED_MESSAGES_RECEIVED[] = {
	IAP2_MSG_REQUEST_AUTHENTICATION_CERTIFICATE,
	IAP2_MSG_REQUEST_AUTHENTICATION_CHALLENGE_RESPONSE,
	IAP2_MSG_AUTHENTICATION_FAILED, IAP2_MSG_AUTHENTICATION_SUCCEEDED,
	IAP2_MSG_EA_OPEN_SESSION, IAP2_MSG_EA_CLOSE_SESSION,
	IAP2_MSG_CARPLAY_AVAILABILITY
};
const size_t IAP2_WIRED_MESSAGES_RECEIVED_COUNT =
	sizeof IAP2_WIRED_MESSAGES_RECEIVED / sizeof IAP2_WIRED_MESSAGES_RECEIVED[0];

struct identity {
	const char *name, *model, *manufacturer, *serial, *firmware_version, *hardware_version;
	const char *language, *ea_protocol;
};

static void put_identity(struct iap2_buf *b, const struct identity *id, const uint16_t *sent,
                         size_t sent_count, const uint16_t *received, size_t received_count,
                         uint8_t power_capability)
{
	const char *language = id->language ? id->language : "en";
	const char *ea_protocol = id->ea_protocol ? id->ea_protocol : "com.shilapi.xcertplay";
	size_t group;

	iap2_put_string(b, 0, id->name);
	iap2_put_string(b, 1, id->model);
	iap2_put_string(b, 2, id->manufacturer);
	iap2_put_string(b, 3, id->serial);
	iap2_put_string(b, 4, id->firmware_version);
	iap2_put_string(b, 5, id->hardware_version);
	iap2_put_u16_list(b, 6, sent, sent_count);
	iap2_put_u16_list(b, 7, received, received_count);
	iap2_put_u8(b, 8, power_capability);
	iap2_put_u16(b, 9, 20);

	group = iap2_group_begin(b, 10);   /* externalAccessoryProtocols */
	iap2_put_u8(b, 0, 1);
	iap2_put_string(b, 1, ea_protocol);
	iap2_put_u8(b, 2, 0);
	iap2_group_end(b, group);

	iap2_put_string(b, 12, language);
	iap2_put_string(b, 13, language);
}

static void put_components(struct iap2_buf *b, const char *name, int with_location)
{
	size_t group;
	if (with_location) {
		group = iap2_group_begin(b, 22);
		iap2_put_u16(b, 0, 0);
		iap2_put_string(b, 1, name);
		iap2_put_void(b, 17);
		iap2_put_void(b, 18);
		iap2_group_end(b, group);
	}
	group = iap2_group_begin(b, 30);   /* RouteGuidanceDisplayComponent */
	iap2_put_u16(b, 0, IAP2_ROUTE_GUIDANCE_COMPONENT_ID);
	iap2_put_string(b, 1, "RouteGuidance");
	iap2_put_u16(b, 2, 64);
	iap2_put_u16(b, 4, 64);
	iap2_put_u16(b, 6, 8);
	iap2_group_end(b, group);
}

void iap2_build_identification_wired(struct iap2_buf *b, const struct iap2_wired_config *c,
                                     int with_location)
{
	const struct identity id = {c->name, c->model, c->manufacturer, c->serial,
	                            c->firmware_version, c->hardware_version, c->language,
	                            c->ea_protocol};
	size_t group;
	put_identity(b, &id, IAP2_WIRED_MESSAGES_SENT, IAP2_WIRED_MESSAGES_SENT_COUNT,
	             IAP2_WIRED_MESSAGES_RECEIVED, IAP2_WIRED_MESSAGES_RECEIVED_COUNT, 2);

	group = iap2_group_begin(b, 16);   /* USBHostTransport */
	iap2_put_u16(b, 0, 0);
	iap2_put_string(b, 1, "USBHostTransport");
	iap2_put_void(b, 2);
	iap2_put_u8(b, 3, (uint8_t)c->usb_interface);
	iap2_put_void(b, 4);
	iap2_group_end(b, group);

	put_components(b, c->name, with_location);
}

void iap2_build_carplay_start_session_wired(struct iap2_buf *b, const struct iap2_wired_config *c)
{
	size_t group = iap2_group_begin(b, 0);   /* IPv6 addresses */
	size_t i;
	for (i = 0; i < c->ip_address_count; i++)
		iap2_put_string(b, 0, c->ip_addresses[i]);
	iap2_group_end(b, group);

	iap2_put_u32(b, 2, (uint32_t)c->airplay_port);
	if (c->device_id)
		iap2_put_string(b, 3, c->device_id);
	iap2_put_string(b, 4, c->public_key_hex);
	iap2_put_string(b, 5, c->source_version);
}

static int availability_of(const uint8_t *body, size_t len, uint16_t id, int *out)
{
	struct iap2_param group, flag;
	uint8_t value;
	int rc;
	*out = -1;
	rc = iap2_param_find(body, len, id, &group);
	if (rc <= 0)
		return rc;
	rc = iap2_param_find(group.data, group.len, 0, &flag);
	if (rc <= 0)
		return rc;
	if (iap2_param_u8(&flag, &value) != 0 || value > 1)
		return -1;
	*out = value;
	return 0;
}

int iap2_parse_carplay_availability(const uint8_t *body, size_t len,
                                    struct iap2_carplay_availability *out)
{
	if (availability_of(body, len, 0, &out->wired) < 0 ||
	    availability_of(body, len, 1, &out->wireless) < 0 ||
	    availability_of(body, len, 2, &out->theme_assets) < 0)
		return -1;
	return 0;
}

static void put_voids(struct iap2_buf *b, const uint16_t *ids, size_t count)
{
	size_t i;
	for (i = 0; i < count; i++)
		iap2_put_void(b, ids[i]);
}

uint16_t iap2_build_subscription(struct iap2_buf *b, int index)
{
	/* Each void parameter asks for one attribute; the numbers are DiPlay's. */
	static const uint16_t media_item[] = {1, 4, 6, 12, 26};
	static const uint16_t playback[] = {0, 1, 7};
	static const uint16_t power[] = {4, 5, 6};
	static const uint16_t communications[] = {0, 4, 5};
	static const uint16_t call_state[] = {0, 1, 2, 3, 4, 11};
	size_t group;

	switch (index) {
	case 0:
		group = iap2_group_begin(b, 0); /* MediaItemAttributes */
		put_voids(b, media_item, sizeof media_item / sizeof media_item[0]);
		iap2_group_end(b, group);
		group = iap2_group_begin(b, 1); /* PlaybackAttributes */
		put_voids(b, playback, sizeof playback / sizeof playback[0]);
		iap2_group_end(b, group);
		return IAP2_MSG_START_NOW_PLAYING_UPDATES;
	case 1:
		iap2_put_u16(b, 0, IAP2_ROUTE_GUIDANCE_COMPONENT_ID);
		iap2_put_void(b, 1);
		iap2_put_void(b, 2);
		return IAP2_MSG_START_ROUTE_GUIDANCE_UPDATES;
	case 2:
		put_voids(b, power, sizeof power / sizeof power[0]);
		return IAP2_MSG_START_POWER_UPDATES;
	case 3:
		put_voids(b, communications, sizeof communications / sizeof communications[0]);
		return IAP2_MSG_START_COMMUNICATIONS_UPDATES;
	default:
		put_voids(b, call_state, sizeof call_state / sizeof call_state[0]);
		return IAP2_MSG_START_CALL_STATE_UPDATES;
	}
}
