#ifndef CPL_IAP2_CLIENT_H
#define CPL_IAP2_CLIENT_H
/*
 * Control-session accessory driver for wired CarPlay bring-up. A pure
 * step function: feed it the control messages the iPhone sends and it returns
 * the control frame to send back and where the handshake now stands.
 *
 *   accessory -> 0x1D01 identification      (cpl_client_identification_frame)
 *   iPhone    -> 0x1D02 accepted
 *   iPhone    -> 0xAA00 request-certificate  => accessory 0xAA01 certificate
 *   iPhone    -> 0xAA02 request-challenge     => accessory 0xAA03 response (signed)
 *   iPhone    -> 0xAA05 authentication-succeeded
 *   iPhone    -> 0x4300 availability (wired)  => accessory 0x4301 start-session
 *
 * The frames are CSM frames (iap2_wire) ready to hand to iap2_link_send on the
 * control session. This is the handshake logic only; the thread that pumps it
 * over the link, the AirPlay side and the post-auth subscriptions live above.
 * Follows the control path of wdijahah/bmw-cic-mmi iap2_client.c (GPL-3.0).
 */
#include "iap2_messages.h"
#include "mfi.h"

enum cpl_client_state {
	CPL_STATE_IDENTIFYING,
	CPL_STATE_AUTHENTICATING,
	CPL_STATE_AUTHENTICATED,
	CPL_STATE_CARPLAY_STARTED,
	CPL_STATE_FAILED
};

enum cpl_client_action {
	CPL_ACT_IGNORED,
	CPL_ACT_IDENT_ACCEPTED,
	CPL_ACT_IDENT_REJECTED,
	CPL_ACT_SENT_CERTIFICATE,
	CPL_ACT_SENT_RESPONSE,
	CPL_ACT_AUTH_SUCCEEDED,
	CPL_ACT_AUTH_FAILED,
	CPL_ACT_SENT_START_SESSION,
	CPL_ACT_CARPLAY_UNAVAILABLE,
	CPL_ACT_ERROR
};

struct cpl_client {
	const struct iap2_wired_config *config;
	const struct cpl_mfi            *mfi;
	enum cpl_client_state            state;
};

void cpl_client_init(struct cpl_client *c, const struct iap2_wired_config *config,
                     const struct cpl_mfi *mfi);

/* The 0x1D01 identification frame to send first. malloc'd; NULL on failure. */
uint8_t *cpl_client_identification_frame(struct cpl_client *c, size_t *frame_len);

/* Handle one received control message. On a reply, sets *out_frame (malloc'd,
 * caller frees) and *out_len; otherwise *out_frame is NULL. Returns the action. */
enum cpl_client_action cpl_client_handle(struct cpl_client *c, uint16_t message_id,
                                         const uint8_t *body, size_t len,
                                         uint8_t **out_frame, size_t *out_len);

/* After AUTH_SUCCEEDED, the accessory sends the Start*Updates subscriptions.
 * Build frame `index` (0..IAP2_SUBSCRIPTION_COUNT-1); malloc'd, caller frees.
 * NULL if index is out of range or on failure. */
uint8_t *cpl_client_subscription_frame(struct cpl_client *c, int index, size_t *frame_len);

#endif /* CPL_IAP2_CLIENT_H */
