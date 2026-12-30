/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/airplay_pairing -- AirPlay (carkit/screen) pairing: pair-setup (SRP6a) and
 * pair-verify (Curve25519/Ed25519), with TLV8 framing and the control / event /
 * DataStream key derivation. This is the SECOND, separate pairing CarPlay needs:
 * distinct from lockdown's RSA/X.509 pair record (cpl/lockdown_pairing) and from
 * the iAP2 MFi auth (cpl/iap2_auth). It sits at the AirPlay layer, above carkit.
 *
 * Faithful port of the DiPlay-lineage cp_pairing (johnsonliu51/lkusinski
 * audi-mmi3g research ports, r11/port/native/src/pairing.c, GPL-3.0-only):
 * Monocypher (vendored) for SHA-512/HKDF/ChaCha20-Poly1305/Ed25519/X25519, and
 * OpenSSL BN_* for the SRP bignum -- dlopen'd on the car, passed a libcrypto
 * path on the host (see cp_pairing_create's crypto_library). The symbol names
 * (cp_pairing_*, cp_tlv8_*) are kept from the reference. Host-tested.
 */
#ifndef CPL_AIRPLAY_PAIRING_H
#define CPL_AIRPLAY_PAIRING_H
#include <stddef.h>
#include <stdint.h>
enum cp_pairing_mode { CP_PAIR_SETUP,CP_PAIR_VERIFY };
struct cp_pairing;
struct cp_pairing_store {
    void *context;
    int (*lookup)(void *,const unsigned char *id,size_t,unsigned char public_key[32]);
    int (*save)(void *,const unsigned char *id,size_t,const unsigned char public_key[32]);
};
/* seed is this accessory's locally generated Ed25519 identity, not an MFi key.
 * Store callbacks must be bounded and atomic; success means material retained.
 * A new instance is required for every control connection/handshake.
 * Uses RAND_bytes and constant-time OpenSSL modular exponentiation for SRP. */
struct cp_pairing *cp_pairing_create(enum cp_pairing_mode,const unsigned char seed[32],
    const unsigned char *id,size_t,const struct cp_pairing_store *,const char *crypto_library,uint64_t now_ms);
int cp_pairing_handle(struct cp_pairing *,const unsigned char *,size_t,unsigned char *,size_t,size_t *,uint64_t now_ms);
int cp_pairing_complete(const struct cp_pairing *);
/* Only after verified mode succeeds. Key directions are accessory read/write. */
int cp_pairing_keys(const struct cp_pairing *,unsigned char read_key[32],unsigned char write_key[32]);
/* Derive one screen/event DataStream key only after verified mode succeeds.
 * from_phone=1 means Output-Encryption-Key in the phone protocol. */
int cp_pairing_stream_key(const struct cp_pairing *,uint64_t connection_id,int from_phone,unsigned char key[32]);
int cp_pairing_event_keys(const struct cp_pairing *,unsigned char read_key[32],unsigned char write_key[32]);
void cp_pairing_destroy(struct cp_pairing *);
int cp_tlv8_get(const unsigned char *,size_t,unsigned type,unsigned char *,size_t,size_t *);
int cp_tlv8_append(unsigned char *,size_t,size_t *,unsigned type,const unsigned char *,size_t);
#endif
