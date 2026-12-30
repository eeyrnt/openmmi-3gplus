/* Control-session accessory driver. See iap2_client.h. */
#include "iap2_client.h"
#include "iap2_auth.h"

#include <stdlib.h>

void cpl_client_init(struct cpl_client *c, const struct iap2_wired_config *config,
                     const struct cpl_mfi *mfi)
{
	c->config = config;
	c->mfi = mfi;
	c->state = CPL_STATE_IDENTIFYING;
}

uint8_t *cpl_client_identification_frame(struct cpl_client *c, size_t *frame_len)
{
	struct iap2_buf body;
	uint8_t *frame;
	iap2_buf_init(&body);
	iap2_build_identification_wired(&body, c->config, 0);
	frame = body.failed ? NULL
	                    : iap2_frame_encode(IAP2_MSG_IDENTIFICATION_INFORMATION,
	                                        body.data, body.len, frame_len);
	iap2_buf_free(&body);
	return frame;
}

uint8_t *cpl_client_subscription_frame(struct cpl_client *c, int index, size_t *frame_len)
{
	struct iap2_buf body;
	uint16_t id;
	uint8_t *frame;
	(void)c;
	if (index < 0 || index >= IAP2_SUBSCRIPTION_COUNT)
		return NULL;
	iap2_buf_init(&body);
	id = iap2_build_subscription(&body, index);
	frame = body.failed ? NULL : iap2_frame_encode(id, body.data, body.len, frame_len);
	iap2_buf_free(&body);
	return frame;
}

static uint8_t *start_session_frame(struct cpl_client *c, size_t *len)
{
	struct iap2_buf body;
	uint8_t *frame;
	iap2_buf_init(&body);
	iap2_build_carplay_start_session_wired(&body, c->config);
	frame = body.failed ? NULL
	                    : iap2_frame_encode(IAP2_MSG_CARPLAY_START_SESSION, body.data, body.len, len);
	iap2_buf_free(&body);
	return frame;
}

enum cpl_client_action cpl_client_handle(struct cpl_client *c, uint16_t message_id,
                                         const uint8_t *body, size_t len,
                                         uint8_t **out_frame, size_t *out_len)
{
	*out_frame = NULL;
	*out_len = 0;

	switch (message_id) {
	case IAP2_MSG_IDENTIFICATION_ACCEPTED:
		c->state = CPL_STATE_AUTHENTICATING;
		return CPL_ACT_IDENT_ACCEPTED;

	case IAP2_MSG_IDENTIFICATION_REJECTED:
		c->state = CPL_STATE_FAILED;
		return CPL_ACT_IDENT_REJECTED;

	case IAP2_MSG_REQUEST_AUTHENTICATION_CERTIFICATE:
		*out_frame = cpl_auth_certificate_frame(c->mfi, out_len);
		if (!*out_frame) { c->state = CPL_STATE_FAILED; return CPL_ACT_ERROR; }
		return CPL_ACT_SENT_CERTIFICATE;

	case IAP2_MSG_REQUEST_AUTHENTICATION_CHALLENGE_RESPONSE:
		*out_frame = cpl_auth_challenge_response_frame(c->mfi, body, len, out_len);
		if (!*out_frame) { c->state = CPL_STATE_FAILED; return CPL_ACT_ERROR; }
		return CPL_ACT_SENT_RESPONSE;

	case IAP2_MSG_AUTHENTICATION_SUCCEEDED:
		c->state = CPL_STATE_AUTHENTICATED;
		return CPL_ACT_AUTH_SUCCEEDED;

	case IAP2_MSG_AUTHENTICATION_FAILED:
		c->state = CPL_STATE_FAILED;
		return CPL_ACT_AUTH_FAILED;

	case IAP2_MSG_CARPLAY_AVAILABILITY: {
		struct iap2_carplay_availability avail;
		if (iap2_parse_carplay_availability(body, len, &avail) != 0)
			return CPL_ACT_ERROR;
		if (avail.wired != 1)
			return CPL_ACT_CARPLAY_UNAVAILABLE;
		*out_frame = start_session_frame(c, out_len);
		if (!*out_frame) { c->state = CPL_STATE_FAILED; return CPL_ACT_ERROR; }
		c->state = CPL_STATE_CARPLAY_STARTED;
		return CPL_ACT_SENT_START_SESSION;
	}

	default:
		return CPL_ACT_IGNORED;
	}
}
