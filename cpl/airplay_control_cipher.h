/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/airplay_control_cipher -- the AirPlay control-channel transform that sits
 * on the carkit stream once cpl/airplay_pairing (pair-verify) has produced the
 * Control read/write keys. Each message is a frame: a 2-byte little-endian
 * length (used as AEAD associated data), then ChaCha20-Poly1305 ciphertext and
 * its 16-byte tag, with an 8-byte message-counter nonce per direction; messages
 * over 16 KiB are split into counted chunks. feed() decrypts an inbound byte
 * stream (buffering partial frames) and send() encrypts outbound messages.
 *
 * Faithful port of the DiPlay-lineage cp_control_cipher (johnsonliu51/lkusinski,
 * r11/port/native/src/control_cipher.c, GPL-3.0-only); Monocypher for the AEAD.
 * Symbol names (cp_control_cipher_*) kept from the reference. Host-tested.
 */
#ifndef CPL_AIRPLAY_CONTROL_CIPHER_H
#define CPL_AIRPLAY_CONTROL_CIPHER_H
#include <stddef.h>
struct cp_control_cipher;
typedef int (*cp_control_output)(void *,const unsigned char *,size_t);
struct cp_control_cipher *cp_control_cipher_create(const unsigned char read_key[32],const unsigned char write_key[32],cp_control_output plaintext,cp_control_output encrypted,void *);
int cp_control_cipher_feed(struct cp_control_cipher *,const unsigned char *,size_t);
int cp_control_cipher_send(struct cp_control_cipher *,const unsigned char *,size_t);
int cp_control_cipher_eof(struct cp_control_cipher *);
void cp_control_cipher_destroy(struct cp_control_cipher *);
#endif
