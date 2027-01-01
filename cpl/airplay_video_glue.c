/* SPDX-License-Identifier: GPL-3.0-only
 * See airplay_video_glue.h. Screen-frame decrypt adapter (Monocypher IETF
 * ChaCha20-Poly1305) and the first-frame lifecycle bridge to cp_app. The AEAD
 * nonce layout matches cpl/airplay_control_cipher (counter in bytes 4..11). */
#include "airplay_video_glue.h"
#include "vendor/monocypher/monocypher.h"
#include <string.h>

#define SCREEN_TAG 16

static void screen_nonce(unsigned char out[12], uint64_t counter)
{
    unsigned i;
    memset(out, 0, 12);
    for (i = 4; i < 12; ++i) { out[i] = (unsigned char)counter; counter >>= 8; }
}

void cp_screen_cipher_init(struct cp_screen_cipher *c, const unsigned char key[32])
{
    if (!c || !key) return;
    memcpy(c->key, key, 32);
    c->counter = 0;
}

int cp_screen_cipher_decrypt(void *user, const uint8_t *in, int in_len,
                             uint8_t *out, int out_cap)
{
    struct cp_screen_cipher *c = (struct cp_screen_cipher *)user;
    unsigned char iv[12];
    crypto_aead_ctx aead;
    int plain;

    if (!c || !in || !out || in_len < SCREEN_TAG) return -1;
    plain = in_len - SCREEN_TAG;
    if (plain > out_cap) return -1;

    screen_nonce(iv, c->counter);
    crypto_aead_init_ietf(&aead, c->key, iv);
    /* in = [ciphertext (plain bytes)][16-byte tag]; no associated data. */
    if (crypto_aead_read(&aead, out, in + plain, (const uint8_t *)0, 0,
                         in, (size_t)plain)) {
        crypto_wipe(&aead, sizeof aead);
        return -1;                       /* auth failure -> caller forces a keyframe */
    }
    crypto_wipe(&aead, sizeof aead);
    c->counter++;
    return plain;
}

/* ---- lifecycle bridge ---- */
static int glue_cfg(void *u, int codec, int w, int h, const uint8_t *cfg, int n)
{
    struct cp_video_app *b = (struct cp_video_app *)u;
    return b->decoder.configure ? b->decoder.configure(b->decoder.user, codec, w, h, cfg, n) : 0;
}
static int glue_feed(void *u, const uint8_t *au, int n, int is_idr)
{
    struct cp_video_app *b = (struct cp_video_app *)u;
    int rc = b->decoder.feed ? b->decoder.feed(b->decoder.user, au, n, is_idr) : 0;
    if (is_idr && rc >= 0 && !b->fired) {
        b->fired = 1;                    /* promote the session on the first good IDR */
        if (b->app)
            cp_app_first_frame(b->app, b->app->generation,
                               b->now ? b->now(b->now_user) : 0);
    }
    return rc;
}
static void glue_reset(void *u)
{
    struct cp_video_app *b = (struct cp_video_app *)u;
    b->fired = 0;
    if (b->decoder.reset) b->decoder.reset(b->decoder.user);
}

void cp_video_app_init(struct cp_video_app *b, const struct cp_video_sink *decoder,
                       struct cp_app *app, uint64_t (*now)(void *), void *now_user)
{
    if (!b) return;
    memset(b, 0, sizeof *b);
    if (decoder) b->decoder = *decoder;
    b->app = app;
    b->now = now;
    b->now_user = now_user;
}

struct cp_video_sink cp_video_app_sink(struct cp_video_app *b)
{
    struct cp_video_sink s;
    s.user = b;
    s.configure = glue_cfg;
    s.feed = glue_feed;
    s.reset = glue_reset;
    return s;
}
