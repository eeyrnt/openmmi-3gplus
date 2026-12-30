/*
 * usbmux wire framing, host side: the packet header the iPhone's usbmux layer
 * uses (TCP-like connections to its services, carried over the CarPlay-config
 * bulk endpoints) and the 20-byte TCP-lite header inside a TCP packet. Pure
 * codec -- no USB, no threads. The on-car connection manager (reader thread,
 * SYN/ACK state, windows) builds on this; here we only build and parse the
 * bytes, so the format is host-verifiable.
 *
 * Framing mirrors the BMW CIC project (GPL-3.0),
 * https://github.com/wdijahah/bmw-cic-mmi cpl/src/wired/usbmux.c, which took it
 * from usbmuxd's device side. Host-tested in test_usbmux_frame.c.
 *
 *   header v1 (8):  u32 protocol, u32 length (whole packet)         [big-endian]
 *   header v2 (16): + u32 magic 0xfeedface, u16 tx_seq, u16 rx_seq
 *   protocol 0 version (v1 header), 1 control, 2 setup, 6 TCP
 *   TCP body (>=20): u16 sport, u16 dport, u32 seq, u32 ack, u8 data-offset<<4,
 *                    u8 flags, u16 window>>8, then payload
 */
#ifndef CPL_USBMUX_FRAME_H
#define CPL_USBMUX_FRAME_H

#include <stddef.h>
#include <stdint.h>

#define USBMUX_PROTO_VERSION 0
#define USBMUX_PROTO_CONTROL 1
#define USBMUX_PROTO_SETUP   2
#define USBMUX_PROTO_TCP     6

#define USBMUX_TH_SYN 0x02
#define USBMUX_TH_RST 0x04
#define USBMUX_TH_ACK 0x10

#define USBMUX_HDR_V1 8
#define USBMUX_HDR_V2 16
#define USBMUX_TCP_HDR 20
#define USBMUX_MAGIC 0xfeedfaceu

struct usbmux_pkt {
    uint32_t proto;
    uint32_t total;          /* whole-packet length from the header */
    int v2;                  /* 1 if parsed with a v2 (16-byte) header */
    uint16_t tx_seq, rx_seq; /* v2 only */
    const uint8_t *body;     /* into the input buffer */
    size_t body_len;
};

struct usbmux_tcp {
    uint16_t sport, dport;
    uint32_t seq, ack, window;
    uint8_t flags;
    const uint8_t *payload;  /* into the input buffer */
    size_t payload_len;
};

/* Builds a usbmux packet (header + optional body) into out. version is the
 * negotiated usbmux version (1 or 2); a v2 header is used when version>=2
 * unless proto is VERSION (as the sender does). tx_seq/rx_seq apply to v2
 * only. Returns the total length, or -1 if it does not fit cap. */
int usbmux_build(int version, uint32_t proto, uint16_t tx_seq, uint16_t rx_seq,
                 const uint8_t *body, size_t blen, uint8_t *out, size_t cap);

/* Parses one packet. version is the negotiated version (sets the header size,
 * matching the sender). Returns 0 and fills out, or -1 if the buffer is
 * shorter than the header or than the packet's declared length. */
int usbmux_parse(int version, const uint8_t *buf, size_t len, struct usbmux_pkt *out);

/* Fills a 20-byte TCP-lite header. window is the real window (stored >>8). */
void usbmux_build_tcp_hdr(uint8_t th[USBMUX_TCP_HDR], uint16_t sport, uint16_t dport,
                          uint32_t seq, uint32_t ack, uint8_t flags, uint32_t window);

/* Parses a TCP body (a packet body with proto TCP). Returns 0 and fills out,
 * or -1 if it is shorter than 20 bytes. Honours the data offset in byte 12;
 * window is returned as the real value (<<8). */
int usbmux_parse_tcp(const uint8_t *body, size_t blen, struct usbmux_tcp *out);

#endif
