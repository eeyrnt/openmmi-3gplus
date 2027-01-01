/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/airplay_audio -- portable CarPlay audio receiver (RTP depacketizer).
 *
 * Unlike the screen stream (TCP, cpl/airplay_video), CarPlay audio is UDP/RTP
 * on three stream types:
 *   100 MainAudio     -- AAC-ELD, ~16/24 kHz mono, speech / telephony / voice
 *   101 AltAudio      -- AAC-LC or PCM, navigation prompts
 *   102 MainHighAudio -- AAC-LC, 44.1/48 kHz stereo, media
 * Each stream carries one codec, negotiated at SETUP; the codec, rate and
 * channel count are passed in at create time. This module parses RTP, reorders
 * within a bounded window, drops duplicates and late packets, decrypts the
 * payload through a caller hook, and hands in-order audio frames (with their
 * RTP timestamp) to an abstract sink. The actual decode + playout is the on-car
 * audio backend, which implements cp_audio_sink.
 *
 * ponytail: the audio cipher is NOT the screen cipher -- CarPlay negotiates
 * AudioUnencrypted vs AudioAES_128_MFi_SAPv1, so decryption is a pluggable hook
 * (NULL = plaintext) the driver fills per the negotiated feature; confirm the
 * exact transform, and whether the RTP header is authenticated, on a capture.
 */
#ifndef CPL_AIRPLAY_AUDIO_H
#define CPL_AIRPLAY_AUDIO_H

#include <stdint.h>
#include <stddef.h>

/* codec tokens (kAirPlayAudioFormat_*) */
#define AU_CODEC_PCM     0x01
#define AU_CODEC_AAC_LC  0x04
#define AU_CODEC_AAC_ELD 0x08
#define AU_CODEC_OPUS    0x20

/* stream types (kAirPlayStreamType_*) */
#define AU_STREAM_MAIN       100   /* AAC-ELD mono: speech / telephony / voice */
#define AU_STREAM_ALT        101   /* AAC-LC / PCM: navigation prompts */
#define AU_STREAM_MAIN_HIGH  102   /* AAC-LC stereo: media */

#define AU_OK        0
#define AU_EPARSE  (-1)
#define AU_ESPACE  (-2)
#define AU_ENOMEM  (-4)

/* The audio decoder/playout seam the on-car backend implements. configure() is
 * called once at stream start; feed() gets one in-order audio frame (raw
 * AAC/Opus/LPCM, codec as configured) with its RTP timestamp. */
struct cp_audio_sink {
    void *user;
    int (*configure)(void *user, int stream_type, int codec, int sample_rate, int channels);
    int (*feed)(void *user, const uint8_t *frame, int len, uint32_t rtp_ts);
    void (*reset)(void *user);   /* optional (may be NULL) */
};

/* Decrypt hook for the RTP payload: writes plaintext to out[0..out_cap),
 * returns plaintext length or <0. NULL => payload is plaintext. */
typedef int (*cp_audio_decrypt)(void *user, const uint8_t *in, int in_len,
                                uint8_t *out, int out_cap);

struct cp_audio;

/* Create a receiver for one audio stream. Calls sink->configure() once. Returns
 * NULL on bad args / alloc failure / configure failure. */
struct cp_audio *cp_audio_create(int stream_type, int codec, int sample_rate, int channels,
                                 const struct cp_audio_sink *sink,
                                 cp_audio_decrypt decrypt, void *decrypt_user);

/* Feed one received UDP datagram (one RTP packet). Reorders within the window
 * and drives the sink in sequence. Returns AU_OK, or a negative code on a fatal
 * alloc error (malformed packets are dropped, not fatal). */
int cp_audio_datagram(struct cp_audio *, const uint8_t *pkt, size_t len);

void cp_audio_reset(struct cp_audio *);
void cp_audio_destroy(struct cp_audio *);

/* ---- uplink (mic -> phone) --------------------------------------------- *
 * Stream 100 (MainAudio) is bidirectional: Siri and phone calls send the
 * head unit's microphone back to the device. The on-car mic driver encodes
 * local audio (AAC-ELD) and calls cp_audio_tx_packet per frame to build the
 * outbound RTP packet, then writes it to the UDP socket. Encryption, if the
 * negotiated feature calls for it, is the same pluggable hook as the receive
 * side (NULL = plaintext). ponytail: the uplink SSRC and payload type come
 * from SETUP; confirm the cipher/AAD on a capture, as on the receive side. */

/* Encrypt hook for an outbound RTP payload: writes ciphertext (possibly
 * longer, e.g. a trailing tag) to out[0..out_cap), returns its length or <0.
 * NULL => payload is sent in the clear. */
typedef int (*cp_audio_encrypt)(void *user, const uint8_t *in, int in_len,
                                uint8_t *out, int out_cap);

struct cp_audio_tx;

struct cp_audio_tx *cp_audio_tx_create(int payload_type, uint32_t ssrc,
                                       cp_audio_encrypt encrypt, void *encrypt_user);

/* Build one RTP packet (incrementing the sequence number) into out[0..out_cap).
 * Returns the total packet length, or AU_ESPACE / AU_ENOMEM. */
int cp_audio_tx_packet(struct cp_audio_tx *, const uint8_t *frame, int frame_len,
                       uint32_t rtp_ts, uint8_t *out, int out_cap);

void cp_audio_tx_destroy(struct cp_audio_tx *);

#endif /* CPL_AIRPLAY_AUDIO_H */
