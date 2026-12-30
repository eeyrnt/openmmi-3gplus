/* Host self-test for the usbmux framing codec: build + parse version, TCP, and
 * the TCP-lite header; check round-trips (incl. the window>>8 quirk) and that
 * truncated input and an over-small buffer are rejected. No USB, no threads. */
#include "usbmux_frame.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    uint8_t out[128];
    struct usbmux_pkt pk;
    struct usbmux_tcp tcp;

    /* VERSION uses a v1 header even at version 2 */
    uint8_t vh[12] = {0};
    vh[3] = 2;  /* major = 2, big-endian */
    int n = usbmux_build(2, USBMUX_PROTO_VERSION, 0, 0, vh, sizeof vh, out, sizeof out);
    assert(n == (int)(USBMUX_HDR_V1 + 12));
    assert(usbmux_parse(2, out, (size_t)n, &pk) == 0);
    assert(pk.proto == USBMUX_PROTO_VERSION && !pk.v2);
    assert(pk.body_len == 12 && memcmp(pk.body, vh, 12) == 0);

    /* TCP packet with a v2 header and a payload, full round trip */
    uint8_t body[64];
    usbmux_build_tcp_hdr(body, 5, 62078, 100, 200, USBMUX_TH_ACK, 131072);
    const char *pl = "hello";
    memcpy(body + USBMUX_TCP_HDR, pl, 5);
    n = usbmux_build(2, USBMUX_PROTO_TCP, 7, 9, body, USBMUX_TCP_HDR + 5, out, sizeof out);
    assert(n == (int)(USBMUX_HDR_V2 + USBMUX_TCP_HDR + 5));
    assert(usbmux_parse(2, out, (size_t)n, &pk) == 0);
    assert(pk.proto == USBMUX_PROTO_TCP && pk.v2 && pk.tx_seq == 7 && pk.rx_seq == 9);
    assert(usbmux_parse_tcp(pk.body, pk.body_len, &tcp) == 0);
    assert(tcp.sport == 5 && tcp.dport == 62078 && tcp.seq == 100 && tcp.ack == 200);
    assert(tcp.flags == USBMUX_TH_ACK && tcp.window == 131072);  /* >>8 then <<8 */
    assert(tcp.payload_len == 5 && memcmp(tcp.payload, pl, 5) == 0);

    /* truncated / rejected */
    assert(usbmux_parse(2, out, 4, &pk) == -1);
    assert(usbmux_parse_tcp(body, 10, &tcp) == -1);
    assert(usbmux_build(2, USBMUX_PROTO_TCP, 0, 0, body, 40, out, 8) == -1);

    printf("usbmux_frame: all ok\n");
    return 0;
}
