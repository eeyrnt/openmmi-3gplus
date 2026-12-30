/*
 * lockdown message framing, host side: the length-prefixed envelope the
 * iPhone's lockdown service (usbmux TCP port 62078, and the services it then
 * starts) wraps every plist in. Pure codec -- no stream I/O, no TLS, no plist
 * parsing. It carries the QueryType / Pair / StartSession / StartService
 * plists both before and after the TLS upgrade; the plist bytes themselves are
 * opaque here and are built/parsed by the lockdown client above this layer.
 *
 * Framing mirrors lkusinski's audi-a8-d4-mmi3gp-carplay-k0942 (GPL-3.0-only),
 * r11/port/protocol/lockdown_channel.c, whose own reference is DiPlay's
 * LockdownPlistChannel.kt. Host-tested in test_lockdown_frame.c.
 *
 *   message: u32 length (big-endian, the plist's byte count), then the plist
 */
#ifndef CPL_LOCKDOWN_FRAME_H
#define CPL_LOCKDOWN_FRAME_H

#include <stddef.h>
#include <stdint.h>

#define LOCKDOWN_HDR  4
#define LOCKDOWN_MAX  (16u * 1024u * 1024u) /* same cap the reference enforces */
#define LOCKDOWN_PORT 62078                 /* usbmux service port for lockdown */

enum {
    LOCKDOWN_OK = 0,      /* a whole message was parsed */
    LOCKDOWN_NEED_MORE = 1, /* fewer than header+length bytes buffered yet */
    LOCKDOWN_BAD = -1     /* length is zero or exceeds LOCKDOWN_MAX */
};

/* Frames a plist: writes the 4-byte big-endian length then the plist into out.
 * Returns the total (LOCKDOWN_HDR + len), or -1 if len is zero, exceeds
 * LOCKDOWN_MAX, or the result does not fit cap. */
int lockdown_build(const uint8_t *plist, size_t len, uint8_t *out, size_t cap);

/* Parses one framed message at the start of buf (a stream buffer). On a whole
 * message: returns LOCKDOWN_OK, points *payload at the plist inside buf, sets
 * *paylen to its length and *consumed to LOCKDOWN_HDR + *paylen. Returns
 * LOCKDOWN_NEED_MORE (consumed 0) when the message is not all buffered yet, or
 * LOCKDOWN_BAD when the declared length is zero or over LOCKDOWN_MAX. */
int lockdown_parse(const uint8_t *buf, size_t len, const uint8_t **payload,
                   size_t *paylen, size_t *consumed);

#endif
