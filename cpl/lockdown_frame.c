/*
 * lockdown message framing codec. The 4-byte big-endian length prefix mirrors
 * lkusinski's audi-a8-d4-mmi3gp-carplay-k0942 (GPL-3.0-only),
 * r11/port/protocol/lockdown_channel.c (reference: DiPlay LockdownPlistChannel.kt).
 * Pure build/parse, no stream I/O, no TLS; host-tested.
 */
#include "lockdown_frame.h"

#include <string.h>

int lockdown_build(const uint8_t *plist, size_t len, uint8_t *out, size_t cap)
{
    if (!plist || !len || len > LOCKDOWN_MAX)
        return -1;
    if (LOCKDOWN_HDR + len > cap)
        return -1;
    out[0] = (uint8_t)(len >> 24);
    out[1] = (uint8_t)(len >> 16);
    out[2] = (uint8_t)(len >> 8);
    out[3] = (uint8_t)len;
    memcpy(out + LOCKDOWN_HDR, plist, len);
    return (int)(LOCKDOWN_HDR + len);
}

int lockdown_parse(const uint8_t *buf, size_t len, const uint8_t **payload,
                   size_t *paylen, size_t *consumed)
{
    size_t plen;
    *payload = NULL;
    *paylen = 0;
    *consumed = 0;
    if (len < LOCKDOWN_HDR)
        return LOCKDOWN_NEED_MORE;
    plen = ((size_t)buf[0] << 24) | ((size_t)buf[1] << 16) |
           ((size_t)buf[2] << 8) | buf[3];
    if (!plen || plen > LOCKDOWN_MAX)
        return LOCKDOWN_BAD;
    if (len < LOCKDOWN_HDR + plen)
        return LOCKDOWN_NEED_MORE;
    *payload = buf + LOCKDOWN_HDR;
    *paylen = plen;
    *consumed = LOCKDOWN_HDR + plen;
    return LOCKDOWN_OK;
}
