/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Host self-test for cpl/airplay_video_glue: the screen-frame decrypt adapter
 * (round-trip against a Monocypher seal, tamper, short input, counter advance)
 * and the lifecycle bridge (first decoded IDR promotes cp_app to ACTIVE, fires
 * once, and a decode failure does not promote).
 */
#include "airplay_video_glue.h"
#include "vendor/monocypher/monocypher.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* seal plaintext the way the phone would: counter nonce (bytes 4..11), no AD,
 * trailing tag. out = [cipher n][tag 16]. */
static void nonce(unsigned char out[12], uint64_t ctr)
{ unsigned i; memset(out, 0, 12); for (i = 4; i < 12; ++i) { out[i] = (unsigned char)ctr; ctr >>= 8; } }
static int seal(const unsigned char key[32], uint64_t ctr,
                const unsigned char *pt, int n, unsigned char *out)
{
    unsigned char iv[12]; crypto_aead_ctx a;
    nonce(iv, ctr); crypto_aead_init_ietf(&a, key, iv);
    crypto_aead_write(&a, out, out + n, (const unsigned char *)0, 0, pt, (size_t)n);
    crypto_wipe(&a, sizeof a);
    return n + 16;
}

/* ---- mock decoder sink ---- */
struct dec { int cfg, feed, reset, fail; };
static int d_cfg(void *u, int c, int w, int h, const unsigned char *p, int n)
{ struct dec *d = u; (void)c;(void)w;(void)h;(void)p;(void)n; d->cfg++; return 0; }
static int d_feed(void *u, const unsigned char *p, int n, int idr)
{ struct dec *d = u; (void)p;(void)n;(void)idr; d->feed++; return d->fail ? -1 : 0; }
static void d_reset(void *u) { struct dec *d = u; d->reset++; }

/* ---- mock cp_app backend ---- */
struct be { int start, stop, acq, rel, promote; };
static int be_start(void *u, uint32_t g) { struct be *b = u; (void)g; b->start++; return 0; }
static int be_stop(void *u, uint32_t g) { struct be *b = u; (void)g; b->stop++; return 0; }
static int be_acq(void *u, enum cp_app_resource r) { struct be *b = u; (void)r; b->acq++; return 0; }
static int be_rel(void *u, enum cp_app_resource r) { struct be *b = u; (void)r; b->rel++; return 0; }
static int be_promote(void *u, uint32_t g) { struct be *b = u; (void)g; b->promote++; return 0; }

/* monotonic fake clock */
struct clk { uint64_t t; };
static uint64_t now_fn(void *u) { struct clk *c = u; return ++c->t; }

static void setup_app(struct cp_app *a, struct be *b, struct clk *k)
{
    struct cp_app_backend bk;
    bk.context = b; bk.start = be_start; bk.stop = be_stop;
    bk.acquire = be_acq; bk.release = be_rel; bk.promote = be_promote;
    assert(cp_app_init(a, &bk, k->t) == 0);
    assert(cp_app_source(a, 1, ++k->t) == 0);
    assert(cp_app_phone(a, 1, ++k->t) == 0);
    assert(a->state == CP_APP_STARTING);
    assert(cp_app_authenticated(a, a->generation, ++k->t) == 0);
}

int main(void)
{
    unsigned char key[32], buf[64], out[64];
    const unsigned char pt[8] = { 'h','e','l','l','o','!','?','.' };
    struct cp_screen_cipher dec;
    int n;

    memset(key, 0x11, sizeof key);

    /* 1. cipher round-trip across two frames (counter advances) */
    cp_screen_cipher_init(&dec, key);
    n = seal(key, 0, pt, (int)sizeof pt, buf);
    assert(cp_screen_cipher_decrypt(&dec, buf, n, out, (int)sizeof out) == (int)sizeof pt);
    assert(memcmp(out, pt, sizeof pt) == 0);
    n = seal(key, 1, pt, (int)sizeof pt, buf);
    assert(cp_screen_cipher_decrypt(&dec, buf, n, out, (int)sizeof out) == (int)sizeof pt);
    assert(memcmp(out, pt, sizeof pt) == 0);
    printf("  screen cipher round-trips, counter advances\n");

    /* 2. tamper is rejected; short input is rejected */
    cp_screen_cipher_init(&dec, key);
    n = seal(key, 0, pt, (int)sizeof pt, buf);
    buf[2] ^= 0x40;
    assert(cp_screen_cipher_decrypt(&dec, buf, n, out, (int)sizeof out) == -1);
    assert(cp_screen_cipher_decrypt(&dec, buf, 8, out, (int)sizeof out) == -1);
    printf("  screen cipher rejects tamper and short frames\n");

    /* 3. lifecycle bridge: first IDR promotes to ACTIVE, fires once */
    {
        struct cp_app a; struct be b; struct clk k; struct dec d;
        struct cp_video_app bridge; struct cp_video_sink s;
        unsigned char au[4] = { 0,0,0,1 };
        memset(&b, 0, sizeof b); memset(&k, 0, sizeof k); memset(&d, 0, sizeof d);
        setup_app(&a, &b, &k);
        {
            struct cp_video_sink inner = { &d, d_cfg, d_feed, d_reset };
            cp_video_app_init(&bridge, &inner, &a, now_fn, &k);
        }
        s = cp_video_app_sink(&bridge);
        assert(s.configure(s.user, AV_CODEC_H264, 800, 480, au, 4) == 0);
        assert(d.cfg == 1);
        assert(s.feed(s.user, au, 4, 1) == 0);      /* first IDR */
        assert(d.feed == 1);
        assert(a.state == CP_APP_ACTIVE);
        assert(b.promote == 1);
        assert(s.feed(s.user, au, 4, 1) == 0);      /* second IDR: no re-fire */
        assert(d.feed == 2 && b.promote == 1);
        s.reset(s.user);
        assert(d.reset == 1 && bridge.fired == 0);
        printf("  bridge promotes session on first IDR, fires once\n");
    }

    /* 4. a decode failure does not promote */
    {
        struct cp_app a; struct be b; struct clk k; struct dec d;
        struct cp_video_app bridge; struct cp_video_sink s;
        unsigned char au[4] = { 0,0,0,1 };
        memset(&b, 0, sizeof b); memset(&k, 0, sizeof k); memset(&d, 0, sizeof d);
        d.fail = 1;
        setup_app(&a, &b, &k);
        {
            struct cp_video_sink inner = { &d, d_cfg, d_feed, d_reset };
            cp_video_app_init(&bridge, &inner, &a, now_fn, &k);
        }
        s = cp_video_app_sink(&bridge);
        assert(s.feed(s.user, au, 4, 1) < 0);       /* decoder rejected the IDR */
        assert(bridge.fired == 0);
        assert(a.state == CP_APP_STARTING);
        assert(b.promote == 0);
        printf("  decode failure keeps session STARTING, no promote\n");
    }

    printf("airplay_video_glue self-test OK\n");
    return 0;
}
