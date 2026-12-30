#ifndef CPL_IAP2_MESSAGES_H
#define CPL_IAP2_MESSAGES_H
/*
 * Control-session messages for the wired CarPlay path. Ports the wired parts of
 * wdijahah/bmw-cic-mmi cpl/src/iap2/iap2_messages.{c,h} (GPL-3.0), which port
 * DiPlay's iap2/message package. Wireless, Wi-Fi, location, power and the
 * now-playing subscriptions are left out — this is the USB bring-up subset.
 */
#include <stddef.h>
#include <stdint.h>
#include "iap2_wire.h"

enum {
	IAP2_MSG_START_IDENTIFICATION        = 0x1D00,
	IAP2_MSG_IDENTIFICATION_INFORMATION  = 0x1D01,
	IAP2_MSG_IDENTIFICATION_ACCEPTED     = 0x1D02,
	IAP2_MSG_IDENTIFICATION_REJECTED     = 0x1D03,
	IAP2_MSG_START_CALL_STATE_UPDATES    = 0x4154,
	IAP2_MSG_STOP_CALL_STATE_UPDATES     = 0x4156,
	IAP2_MSG_START_COMMUNICATIONS_UPDATES = 0x4157,
	IAP2_MSG_STOP_COMMUNICATIONS_UPDATES  = 0x4159,
	IAP2_MSG_CARPLAY_AVAILABILITY        = 0x4300,
	IAP2_MSG_CARPLAY_START_SESSION       = 0x4301,
	IAP2_MSG_START_NOW_PLAYING_UPDATES   = 0x5000,
	IAP2_MSG_STOP_NOW_PLAYING_UPDATES    = 0x5002,
	IAP2_MSG_START_ROUTE_GUIDANCE_UPDATES = 0x5200,
	IAP2_MSG_STOP_ROUTE_GUIDANCE_UPDATES  = 0x5203,
	IAP2_MSG_REQUEST_AUTHENTICATION_CERTIFICATE        = 0xAA00,
	IAP2_MSG_AUTHENTICATION_CERTIFICATE                = 0xAA01,
	IAP2_MSG_REQUEST_AUTHENTICATION_CHALLENGE_RESPONSE = 0xAA02,
	IAP2_MSG_AUTHENTICATION_RESPONSE                   = 0xAA03,
	IAP2_MSG_AUTHENTICATION_FAILED                     = 0xAA04,
	IAP2_MSG_AUTHENTICATION_SUCCEEDED                  = 0xAA05,
	IAP2_MSG_START_POWER_UPDATES = 0xAE00,
	IAP2_MSG_STOP_POWER_UPDATES  = 0xAE02,
	IAP2_MSG_POWER_SOURCE_UPDATE = 0xAE03,
	IAP2_MSG_EA_OPEN_SESSION  = 0xEA00,
	IAP2_MSG_EA_CLOSE_SESSION = 0xEA01
};

#define IAP2_ROUTE_GUIDANCE_COMPONENT_ID 42
#define IAP2_MAX_IP_ADDRESSES 4

extern const uint16_t IAP2_WIRED_MESSAGES_SENT[];
extern const size_t   IAP2_WIRED_MESSAGES_SENT_COUNT;
extern const uint16_t IAP2_WIRED_MESSAGES_RECEIVED[];
extern const size_t   IAP2_WIRED_MESSAGES_RECEIVED_COUNT;

struct iap2_wired_config {
	const char *name, *model, *manufacturer, *serial;
	const char *firmware_version, *hardware_version;
	const char *language;    /* NULL = "en" */
	const char *ea_protocol; /* NULL = "com.shilapi.xcertplay" */
	int usb_interface;       /* iPhone's CarPlay USB interface number */
	/* AirPlay receiver fields for CarPlayStartSession (0x4301) */
	const char *ip_addresses[IAP2_MAX_IP_ADDRESSES];
	size_t ip_address_count;
	int airplay_port;
	const char *device_id;
	const char *public_key_hex;
	const char *source_version;
};

/* 0x1D01 IdentificationInformation, wired variant: appends the body to b. */
void iap2_build_identification_wired(struct iap2_buf *b, const struct iap2_wired_config *config,
                                     int with_location);
/* 0x4301 CarPlayStartSession, wired variant. */
void iap2_build_carplay_start_session_wired(struct iap2_buf *b,
                                            const struct iap2_wired_config *config);

/* The Start*Updates messages the accessory sends after authentication, in
 * order. iap2_build_subscription appends message `index` (0..COUNT-1) and
 * returns its message id. */
#define IAP2_SUBSCRIPTION_COUNT 5
uint16_t iap2_build_subscription(struct iap2_buf *b, int index);

/* 0x4300 CarPlayAvailability: each flag is 1 available, 0 unavailable, -1 not stated. */
struct iap2_carplay_availability { int wired, wireless, theme_assets; };
int iap2_parse_carplay_availability(const uint8_t *body, size_t len,
                                    struct iap2_carplay_availability *out);

#endif /* CPL_IAP2_MESSAGES_H */
