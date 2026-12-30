/*
 * usbmux wire framing codec. Byte layout mirrors the BMW CIC project (GPL-3.0),
 * https://github.com/wdijahah/bmw-cic-mmi cpl/src/wired/usbmux.c (from usbmuxd's
 * device side). Pure build/parse, no USB, no threads; host-tested.
 */
#include "usbmux_frame.h"

#include <string.h>

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static size_t hdr_size(int version, uint32_t proto)
{
    return (version >= 2 && proto != USBMUX_PROTO_VERSION) ? USBMUX_HDR_V2 : USBMUX_HDR_V1;
}

int usbmux_build(int version, uint32_t proto, uint16_t tx_seq, uint16_t rx_seq,
                 const uint8_t *body, size_t blen, uint8_t *out, size_t cap)
{
    size_t mh = hdr_size(version, proto);
    size_t total = mh + blen;
    if (total > cap)
        return -1;
    memset(out, 0, mh);
    put32(out, proto);
    put32(out + 4, (uint32_t)total);
    if (mh == USBMUX_HDR_V2) {
        put32(out + 8, USBMUX_MAGIC);
        put16(out + 12, tx_seq);
        put16(out + 14, rx_seq);
    }
    if (blen)
        memcpy(out + mh, body, blen);
    return (int)total;
}

int usbmux_parse(int version, const uint8_t *buf, size_t len, struct usbmux_pkt *out)
{
    uint32_t proto, total;
    size_t mh;
    if (len < USBMUX_HDR_V1)
        return -1;
    proto = get32(buf);
    mh = hdr_size(version, proto);
    if (len < mh)
        return -1;
    total = get32(buf + 4);
    if (total < mh || total > len)
        return -1;
    memset(out, 0, sizeof(*out));
    out->proto = proto;
    out->total = total;
    out->v2 = (mh == USBMUX_HDR_V2);
    if (out->v2) {
        out->tx_seq = get16(buf + 12);
        out->rx_seq = get16(buf + 14);
    }
    out->body = buf + mh;
    out->body_len = total - mh;
    return 0;
}

void usbmux_build_tcp_hdr(uint8_t th[USBMUX_TCP_HDR], uint16_t sport, uint16_t dport,
                          uint32_t seq, uint32_t ack, uint8_t flags, uint32_t window)
{
    memset(th, 0, USBMUX_TCP_HDR);
    put16(th, sport);
    put16(th + 2, dport);
    put32(th + 4, seq);
    put32(th + 8, ack);
    th[12] = (USBMUX_TCP_HDR / 4) << 4; /* data offset, in 32-bit words */
    th[13] = flags;
    put16(th + 14, (uint16_t)(window >> 8));
}

int usbmux_parse_tcp(const uint8_t *body, size_t blen, struct usbmux_tcp *out)
{
    size_t off;
    if (blen < USBMUX_TCP_HDR)
        return -1;
    memset(out, 0, sizeof(*out));
    out->sport = get16(body);
    out->dport = get16(body + 2);
    out->seq = get32(body + 4);
    out->ack = get32(body + 8);
    off = (size_t)(body[12] >> 4) * 4;
    if (off < USBMUX_TCP_HDR || off > blen)
        off = USBMUX_TCP_HDR;
    out->flags = body[13];
    out->window = (uint32_t)get16(body + 14) << 8;
    out->payload = body + off;
    out->payload_len = blen - off;
    return 0;
}
