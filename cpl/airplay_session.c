/* SPDX-License-Identifier: GPL-3.0-only
 * See airplay_session.h. Pure coordination: construct receivers per opened
 * stream, derive keys through the provider, route bytes, tear down. No sockets,
 * no RTSP, no crypto library -- those stay in the on-car session driver. */
#include "airplay_session.h"
#include "airplay_video_glue.h"
#include <stdlib.h>
#include <string.h>

struct cp_session {
    struct cp_app *app;
    cp_session_key_fn keyfn; void *key_user;
    uint64_t (*now)(void *); void *now_user;
    struct cp_video_sink real_video;
    struct cp_audio_sink real_audio;

    struct cp_video       *video;
    struct cp_screen_cipher vcipher;
    struct cp_video_app     vbridge;
    struct cp_video_sink    vbridge_sink;

    struct { int type; struct cp_audio *rx; } au[3];
    int n_au;

    struct cp_audio_tx *mic;
};

struct cp_session *cp_session_create(struct cp_app *app,
                                     cp_session_key_fn keyfn, void *key_user,
                                     uint64_t (*now)(void *), void *now_user,
                                     const struct cp_video_sink *decoder,
                                     const struct cp_audio_sink *audio_out)
{
    struct cp_session *s;
    if (!app || !keyfn || !now || !decoder || !audio_out) return NULL;
    s = (struct cp_session *)calloc(1, sizeof *s);
    if (!s) return NULL;
    s->app = app;
    s->keyfn = keyfn; s->key_user = key_user;
    s->now = now; s->now_user = now_user;
    s->real_video = *decoder;
    s->real_audio = *audio_out;
    return s;
}

static int find_au(struct cp_session *s, int type)
{
    int i;
    for (i = 0; i < s->n_au; i++) if (s->au[i].type == type) return i;
    return -1;
}

static void drop_au(struct cp_session *s, int idx)
{
    cp_audio_destroy(s->au[idx].rx);
    s->au[idx] = s->au[s->n_au - 1];     /* order does not matter */
    s->n_au--;
}

static int open_video(struct cp_session *s, uint64_t connection_id)
{
    unsigned char key[32];
    if (s->video) { cp_video_destroy(s->video); s->video = NULL; }
    if (s->keyfn(s->key_user, 110, connection_id, 1, key) != 0) return -1;
    cp_screen_cipher_init(&s->vcipher, key);
    cp_video_app_init(&s->vbridge, &s->real_video, s->app, s->now, s->now_user);
    s->vbridge_sink = cp_video_app_sink(&s->vbridge);
    s->video = cp_video_create(&s->vbridge_sink, cp_screen_cipher_decrypt, &s->vcipher);
    return s->video ? 0 : -1;
}

int cp_session_open_stream(struct cp_session *s, int stream_type, uint64_t connection_id,
                           int codec, int sample_rate, int channels)
{
    int idx;
    struct cp_audio *rx;
    if (!s) return -1;
    if (stream_type == 110) return open_video(s, connection_id);
    if (stream_type != AU_STREAM_MAIN && stream_type != AU_STREAM_ALT
        && stream_type != AU_STREAM_MAIN_HIGH) return -1;

    idx = find_au(s, stream_type);
    if (idx >= 0) drop_au(s, idx);          /* replace on reopen */
    if (s->n_au >= 3) return -1;
    /* ponytail: audio decrypt hook is NULL until the CarPlay audio cipher is
     * confirmed; frames reach the sink as received. */
    rx = cp_audio_create(stream_type, codec, sample_rate, channels, &s->real_audio, NULL, NULL);
    if (!rx) return -1;
    s->au[s->n_au].type = stream_type;
    s->au[s->n_au].rx = rx;
    s->n_au++;
    return 0;
}

int cp_session_open_mic(struct cp_session *s, int payload_type, uint32_t ssrc)
{
    if (!s) return -1;
    if (s->mic) { cp_audio_tx_destroy(s->mic); s->mic = NULL; }
    s->mic = cp_audio_tx_create(payload_type, ssrc, NULL, NULL);
    return s->mic ? 0 : -1;
}

int cp_session_feed_video(struct cp_session *s, const uint8_t *data, size_t len)
{
    if (!s || !s->video) return -1;
    return cp_video_feed(s->video, data, len);
}

int cp_session_feed_audio(struct cp_session *s, int stream_type, const uint8_t *pkt, size_t len)
{
    int idx;
    if (!s) return -1;
    idx = find_au(s, stream_type);
    if (idx < 0) return -1;
    return cp_audio_datagram(s->au[idx].rx, pkt, len);
}

int cp_session_mic_packet(struct cp_session *s, const uint8_t *frame, int frame_len,
                          uint32_t rtp_ts, uint8_t *out, int out_cap)
{
    if (!s || !s->mic) return -1;
    return cp_audio_tx_packet(s->mic, frame, frame_len, rtp_ts, out, out_cap);
}

int cp_session_take_keyframe_request(struct cp_session *s)
{
    if (!s || !s->video) return 0;
    return cp_video_take_keyframe_request(s->video);
}

void cp_session_close_stream(struct cp_session *s, int stream_type)
{
    int idx;
    if (!s) return;
    if (stream_type == 110) {
        if (s->video) { cp_video_destroy(s->video); s->video = NULL; }
        return;
    }
    idx = find_au(s, stream_type);
    if (idx >= 0) drop_au(s, idx);
    if (stream_type == AU_STREAM_MAIN && s->mic) {
        cp_audio_tx_destroy(s->mic); s->mic = NULL;
    }
}

void cp_session_destroy(struct cp_session *s)
{
    int i;
    if (!s) return;
    if (s->video) cp_video_destroy(s->video);
    for (i = 0; i < s->n_au; i++) cp_audio_destroy(s->au[i].rx);
    cp_audio_tx_destroy(s->mic);
    free(s);
}
