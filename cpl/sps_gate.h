/* SPDX-License-Identifier: GPL-3.0-only
 *
 * sps_gate — profile-gate swap shim for the CarPlay port (decoder-port recipe
 * step 3; the on-car anchors are kept in the offline notes, not here).
 *
 * The factory io-media-nvidia H.264 path accepts only Baseline <= Level 3
 * (a profile-string gate). CarPlay streams High/CABAC. This shim lets us pass
 * that gate without lying to our own decoder:
 *
 *   - sps_gate_rewrite(): take the stream's real SPS NAL (High/Main/Baseline) and
 *     emit a Baseline profile_idc=66, level_idc<=30 SPS NAL that the gate accepts,
 *     preserving picture geometry exactly (so the factory sizes its frame buffers
 *     right). The ORIGINAL NAL is stashed, keyed by its sps_id.
 *   - sps_gate_real(): give our High decoder (c64avc) the stashed ORIGINAL SPS for
 *     that sps_id, so it configures from the true parameters, never the stand-in.
 *
 * Self-contained, no deps (host + QNX SH build). Exp-Golomb and SPS field order
 * mirror the validated c64avc parser (harness/.../c64avc_bitstream.c); the writer
 * is new (a decoder only reads). Works on ONE NAL unit starting at the NAL header
 * byte (0x67...) — the caller strips Annex-B start codes / AVCC length prefixes.
 */
#ifndef CPL_SPS_GATE_H
#define CPL_SPS_GATE_H

#include <stdint.h>

#define SPS_GATE_MAX_SPS 32   /* H.264 sps_id is 0..31 */
#define SPS_GATE_MAX_NAL 256  /* stored SPS NAL bytes (real SPS NALs are < 64B) */

/* error returns (all negative) */
#define SPS_GATE_EPARSE  (-1) /* malformed / truncated SPS */
#define SPS_GATE_EUNSUP  (-2) /* field we won't re-encode (e.g. frame_mbs_only=0) */
#define SPS_GATE_ESPACE  (-3) /* out buffer / stash too small */
#define SPS_GATE_ENONE   (-4) /* no stashed SPS for that id */

/* Rewrite one SPS NAL into a Baseline-L3 SPS NAL the gate accepts, preserving
 * geometry, and stash the original keyed by sps_id. Returns out length (>0) or a
 * negative SPS_GATE_* code. Nothing is stashed on error. */
int sps_gate_rewrite(const uint8_t *nal, int nal_len, uint8_t *out, int out_cap);

/* Return the stashed ORIGINAL SPS NAL for sps_id. Sets *nal to an internal
 * buffer (valid until the next rewrite of that id or sps_gate_reset). Returns
 * length (>0) or SPS_GATE_ENONE. */
int sps_gate_real(int sps_id, const uint8_t **nal);

/* Read sps_id from any SPS NAL (for the decoder side to key the lookup).
 * Returns 0..31 or a negative SPS_GATE_* code. */
int sps_gate_id(const uint8_t *nal, int nal_len);

/* Compute display width/height in luma samples (frame cropping applied) from
 * an SPS NAL, reusing the same parser as sps_gate_rewrite. Either pointer may
 * be NULL. Returns 0 on success or a negative SPS_GATE_* code. */
int sps_gate_dims(const uint8_t *nal, int nal_len, int *width, int *height);

/* Drop every stashed SPS (e.g. on session restart). */
void sps_gate_reset(void);

#endif /* CPL_SPS_GATE_H */
