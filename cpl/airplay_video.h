/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/airplay_video -- portable CarPlay screen-stream (stream 110) receiver.
 *
 * Reassembles the 128-byte-header screen messages, turns the iPhone's H.264
 * feed (High/CABAC in practice) into decoder-ready Annex-B access units, and
 * drives an abstract decoder sink. Everything here is hardware- and
 * codec-library-independent: the actual H.264 decode is the DM642 bring-up
 * seam (one of the pieces in docs/oncar-bringup.md), which implements
 * cp_video_sink. Encrypted frame bodies are decrypted through a caller hook so
 * the screen DataStream cipher stays separate and this stays host-testable.
 *
 * CarPlay video is H.264 High Profile 3.1; the profile is NOT negotiable, so
 * the receiver must decode High. This module does not transcode -- it frames
 * and routes, and hands the real stream to whatever sink can decode High.
 */
#ifndef CPL_AIRPLAY_VIDEO_H
#define CPL_AIRPLAY_VIDEO_H

#include <stdint.h>
#include <stddef.h>

#define AV_CODEC_H264 0

#define AV_OK        0
#define AV_EPARSE  (-1)   /* malformed config / stream framing */
#define AV_ESPACE  (-2)   /* SPS+PPS config larger than we hold */
#define AV_ENOMEM  (-4)   /* allocation failed */

/* The decoder seam the on-car DM642 glue implements. Everything above it is
 * portable. configure() gets the Annex-B SPS+PPS; feed() gets one Annex-B
 * access unit (SPS/PPS prepended on an IDR). Both return 0 on success; feed()
 * returns <0 to mean "decode error, I need a fresh keyframe". */
struct cp_video_sink {
    void *user;
    int (*configure)(void *user, int codec, int width, int height,
                     const uint8_t *config, int config_len);
    int (*feed)(void *user, const uint8_t *au, int au_len, int is_idr);
    void (*reset)(void *user);   /* optional (may be NULL) */
};

/* Decrypt hook for opcode-0 (encrypted) frame bodies: writes plaintext into
 * out[0..out_cap), returns plaintext length or <0 on failure. Config frames
 * are plaintext and never pass through here. NULL => bodies are already
 * plaintext (host tests). */
typedef int (*cp_video_decrypt)(void *user, const uint8_t *in, int in_len,
                                uint8_t *out, int out_cap);

struct cp_video;

struct cp_video *cp_video_create(const struct cp_video_sink *sink,
                                 cp_video_decrypt decrypt, void *decrypt_user);

/* Feed raw screen-stream bytes (TCP stream 110). Reassembles messages and
 * drives the sink. Returns AV_OK, or a negative code on a fatal framing/alloc
 * error (per-frame decode trouble is handled by the keyframe gate instead). */
int cp_video_feed(struct cp_video *, const uint8_t *data, size_t len);

/* Non-zero (and clears) if the pipeline wants the receiver to send a
 * ForceKeyFrame on the command channel. */
int cp_video_take_keyframe_request(struct cp_video *);

void cp_video_reset(struct cp_video *);
void cp_video_destroy(struct cp_video *);

/* Build the ForceKeyFrame command message -- a 128-byte header, opcode 3, empty
 * body -- for the session driver to send on the command channel when
 * cp_video_take_keyframe_request() returns non-zero. Writes to out[0..out_cap);
 * returns the length (128) or AV_ESPACE. ponytail: opcode value and channel are
 * confirmed against a live capture, same as the receive-side offsets. */
int cp_video_build_keyframe_request(uint8_t *out, int out_cap);

#endif /* CPL_AIRPLAY_VIDEO_H */
