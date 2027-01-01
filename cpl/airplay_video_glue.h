/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/airplay_video_glue -- the two thin seams that connect the portable
 * screen-stream receiver (cpl/airplay_video) to the rest of the stack:
 *
 *   1. cp_screen_cipher  -- a decrypt adapter for cp_video's decrypt hook. The
 *      stream-110 frame bodies (opcode 0) are ChaCha20-Poly1305 IETF, keyed by
 *      the screen DataStream key that airplay_pairing derives after pair-verify.
 *
 *   2. cp_video_app      -- a lifecycle bridge: wrap the real (on-car) decoder
 *      sink so that the first successfully decoded IDR calls cp_app_first_frame,
 *      moving the CarPlay session from STARTING to ACTIVE. Keyframe requests
 *      stay a poll on cp_video_take_keyframe_request() that the session driver
 *      forwards on the command channel.
 */
#ifndef CPL_AIRPLAY_VIDEO_GLUE_H
#define CPL_AIRPLAY_VIDEO_GLUE_H

#include <stdint.h>
#include "airplay_video.h"
#include "app.h"

/* ---- screen DataStream decrypt adapter (a cp_video_decrypt) ---- */
struct cp_screen_cipher { unsigned char key[32]; uint64_t counter; };

/* Load the 32-byte screen key and reset the per-frame counter. The driver gets
 * the key from the completed pair-verify:
 *     cp_pairing_stream_key(p, screen_connection_id, 1, key)   // from_phone=1
 * (the Output-Encryption-Key the phone encrypts the screen stream with), then
 * cp_screen_cipher_init(&sc, key). Kept decoupled so this module needs no
 * OpenSSL/dlopen. */
void cp_screen_cipher_init(struct cp_screen_cipher *, const unsigned char key[32]);

/* cp_video_decrypt hook: user is a struct cp_screen_cipher *. in = ciphertext
 * followed by its 16-byte Poly1305 tag; plaintext is written to out. Returns
 * the plaintext length (>=0), or -1 on a short buffer or an auth failure (which
 * makes cp_video request a fresh keyframe).
 *
 * ponytail: nonce = a bare per-frame counter in bytes 4..11 (the control-cipher
 * shape), tag trailing, no associated data. Confirm the exact nonce source and
 * whether the 128-byte transport header is AEAD AD against a live stream-110
 * capture at on-car bring-up; any of those is a one-spot fix here. */
int cp_screen_cipher_decrypt(void *user, const uint8_t *in, int in_len,
                             uint8_t *out, int out_cap);

/* ---- lifecycle bridge: first decoded IDR -> cp_app_first_frame ---- */
struct cp_video_app {
    struct cp_video_sink decoder;      /* the real on-car decoder sink */
    struct cp_app        *app;         /* CarPlay lifecycle state machine */
    uint64_t (*now)(void *);           /* monotonic clock for cp_app */
    void     *now_user;
    int       fired;                   /* first-frame fired this session */
};

void cp_video_app_init(struct cp_video_app *, const struct cp_video_sink *decoder,
                       struct cp_app *app, uint64_t (*now)(void *), void *now_user);

/* The sink to hand to cp_video_create(): forwards to the decoder and fires the
 * first-frame lifecycle step once an IDR decodes. */
struct cp_video_sink cp_video_app_sink(struct cp_video_app *);

#endif /* CPL_AIRPLAY_VIDEO_GLUE_H */
