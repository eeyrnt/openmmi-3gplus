/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/decode_ffmpeg -- a host-side implementation of the cp_video_sink and
 * cp_audio_sink seams, backed by libavcodec (FFmpeg). This is the decoder the
 * repo otherwise leaves as the on-car DM642 bring-up seam: here we drive a real
 * software decoder instead, so the whole screen/audio pipeline runs and is
 * testable on a laptop, and a dev/desktop build gets working H.264 High + AAC
 * without the DSP. (The harness already depends on FFmpeg as the host reference
 * decoder -- see harness/driver.c; this exposes it through the actual seam.)
 *
 * It decodes what CarPlay actually sends -- H.264 High Profile (CABAC) and
 * AAC-LC/ELD -- and hands *decoded-ready* frames downstream: I420 video and
 * interleaved S16 PCM, through the two callbacks below. Wire the callbacks to
 * your renderer / audio playout.
 *
 * Nothing above this seam changes: cp_video_create()/cp_audio_create() get the
 * sink returned by cp_ffmpeg_video_sink()/cp_ffmpeg_audio_sink() exactly where
 * the DM642 sink would go.
 */
#ifndef CPL_DECODE_FFMPEG_H
#define CPL_DECODE_FFMPEG_H

#include <stdint.h>
#include "airplay_video.h"
#include "airplay_audio.h"

/* Decoded video frame: I420 (YUV420P). planes[0..2] = Y,U,V; strides[0..2] =
 * line sizes (>= width; may be padded, so honor the stride). Valid only for the
 * duration of the call -- copy/upload before returning. pts is the decoder's
 * presentation timestamp (AV_NOPTS -> -1). */
typedef void (*cp_yuv_cb)(void *user, int width, int height,
                          const uint8_t *const planes[3], const int strides[3],
                          int64_t pts);

/* Decoded audio: interleaved signed-16 PCM, nb_samples per channel. rtp_ts is
 * the timestamp passed to feed(). Valid only for the duration of the call. */
typedef void (*cp_pcm_cb)(void *user, int sample_rate, int channels,
                          const int16_t *interleaved, int nb_samples,
                          uint32_t rtp_ts);

/* ---- video ---- */
struct cp_ffmpeg_video;
struct cp_ffmpeg_video *cp_ffmpeg_video_new(cp_yuv_cb cb, void *cb_user);
/* The sink to hand to cp_video_create(). Lives as long as the handle does. */
struct cp_video_sink cp_ffmpeg_video_sink(struct cp_ffmpeg_video *);
void cp_ffmpeg_video_free(struct cp_ffmpeg_video *);

/* ---- audio ---- */
struct cp_ffmpeg_audio;
struct cp_ffmpeg_audio *cp_ffmpeg_audio_new(cp_pcm_cb cb, void *cb_user);
struct cp_audio_sink cp_ffmpeg_audio_sink(struct cp_ffmpeg_audio *);
void cp_ffmpeg_audio_free(struct cp_ffmpeg_audio *);

#endif /* CPL_DECODE_FFMPEG_H */
