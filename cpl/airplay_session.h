/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/airplay_session -- the CarPlay media session coordinator.
 *
 * This is the spine that ties the portable pieces together. The RTSP/pairing
 * layer negotiates streams at SETUP and tells this module which ones opened;
 * for each, the coordinator derives the stream key (through a provider callback,
 * so it needs no OpenSSL here), instantiates the right receiver, and routes the
 * stream's bytes to it:
 *
 *   110 Screen     -> cp_video, decrypted with the screen DataStream cipher,
 *                     bridged to cp_app so the first decoded IDR -> ACTIVE.
 *   100 MainAudio  -> cp_audio (down) + cp_audio_tx (mic up: Siri / calls).
 *   101 AltAudio   -> cp_audio (navigation prompts).
 *   102 MainHigh   -> cp_audio (media).
 *
 * The real decoder (video) and audio output are caller-supplied sinks: the
 * coordinator stays hardware- and codec-independent and host-testable. The
 * session driver still owns the sockets, the RTSP negotiation and the command
 * channel; this module owns only which receiver exists and where bytes go.
 *
 * ponytail: audio frame bodies are fed to the sink as received -- the CarPlay
 * audio cipher (AudioUnencrypted vs AudioAES_128_MFi_SAPv1) is unconfirmed, so
 * no audio decrypt is wired here yet; add it as a per-stream hook once a capture
 * settles it. Only the screen cipher, which is known, is wired.
 */
#ifndef CPL_AIRPLAY_SESSION_H
#define CPL_AIRPLAY_SESSION_H

#include <stdint.h>
#include <stddef.h>
#include "airplay_video.h"
#include "airplay_audio.h"
#include "app.h"

/* Derive a stream's 32-byte key. Wired on-car to cp_pairing_stream_key(p,
 * connection_id, from_phone, key); from_phone=1 is the Output-Encryption-Key
 * the phone encrypts its outbound streams with. Returns 0 on success. */
typedef int (*cp_session_key_fn)(void *user, int stream_type, uint64_t connection_id,
                                 int from_phone, unsigned char key[32]);

struct cp_session;

/* decoder = the on-car H.264 sink; audio_out = the on-car audio sink. Both are
 * copied. now() is the monotonic clock cp_app uses for the first-frame step. */
struct cp_session *cp_session_create(struct cp_app *app,
                                     cp_session_key_fn keyfn, void *key_user,
                                     uint64_t (*now)(void *), void *now_user,
                                     const struct cp_video_sink *decoder,
                                     const struct cp_audio_sink *audio_out);

/* Open a receive stream negotiated at SETUP. codec/rate/channels apply to audio
 * streams; video (110) takes its config in-band and ignores them. Reopening a
 * stream type replaces it. Returns 0, or <0 on bad args / alloc failure. */
int cp_session_open_stream(struct cp_session *, int stream_type, uint64_t connection_id,
                           int codec, int sample_rate, int channels);

/* Open the microphone uplink (the return path of stream 100). payload_type and
 * ssrc come from SETUP. Returns 0 or <0. */
int cp_session_open_mic(struct cp_session *, int payload_type, uint32_t ssrc);

/* Route stream bytes to the matching receiver. Return the receiver's code
 * (0 on success), or <0 if no such stream is open. */
int cp_session_feed_video(struct cp_session *, const uint8_t *data, size_t len);
int cp_session_feed_audio(struct cp_session *, int stream_type, const uint8_t *pkt, size_t len);

/* Build one outbound mic RTP packet (stream 100 uplink). Returns length or <0. */
int cp_session_mic_packet(struct cp_session *, const uint8_t *frame, int frame_len,
                          uint32_t rtp_ts, uint8_t *out, int out_cap);

/* Non-zero (and clears) when the video pipeline wants a ForceKeyFrame sent on
 * the command channel; the driver forwards it with cp_video_build_keyframe_request. */
int cp_session_take_keyframe_request(struct cp_session *);

void cp_session_close_stream(struct cp_session *, int stream_type);
void cp_session_destroy(struct cp_session *);

#endif /* CPL_AIRPLAY_SESSION_H */
