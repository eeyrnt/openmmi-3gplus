#ifndef CPL_IAP2_ACCESSORY_H
#define CPL_IAP2_ACCESSORY_H
/*
 * The whole iAP2 accessory, driven as one unit: the link engine (iap2_link)
 * carrying the control session, with the control-session driver (iap2_client)
 * on top. Pure bytes-in / bytes-out, no I/O and no clock — a transport above
 * pumps it (see transport.h). This is the integration layer that was BMW's
 * iap2_client worker thread, minus the OS.
 *
 * Drive it like the link engine:
 *   cpl_accessory_start()        — bring the link up; the accessory speaks first
 *   cpl_accessory_feed()         — bytes read from the phone (USB / tunnel)
 *   cpl_accessory_take_output()  — bytes to write back to the phone
 *   cpl_accessory_advance_time() — run the link timers
 * On link-up it sends identification; it answers the MFi auth handshake, asks
 * for CarPlay start when the phone reports it available, then sends the
 * Start*Updates subscriptions. cpl_accessory_state() tracks how far it got.
 */
#include <stdint.h>
#include "iap2_client.h"

struct cpl_accessory;

struct cpl_accessory *cpl_accessory_new(const struct iap2_wired_config *config,
                                        const struct cpl_mfi *mfi);
void cpl_accessory_free(struct cpl_accessory *a);

void cpl_accessory_start(struct cpl_accessory *a, int64_t now_ms);
void cpl_accessory_feed(struct cpl_accessory *a, const uint8_t *bytes, size_t len, int64_t now_ms);
void cpl_accessory_advance_time(struct cpl_accessory *a, int64_t now_ms);
int64_t cpl_accessory_next_deadline(const struct cpl_accessory *a);

/* Bytes to write to the phone; NULL / *len 0 when there is nothing pending. */
const uint8_t *cpl_accessory_take_output(struct cpl_accessory *a, size_t *len);

enum cpl_client_state cpl_accessory_state(const struct cpl_accessory *a);
int cpl_accessory_link_dead(const struct cpl_accessory *a);

#endif /* CPL_IAP2_ACCESSORY_H */
