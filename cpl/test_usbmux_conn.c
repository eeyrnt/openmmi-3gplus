/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for cpl/usbmux_conn: drives the connection state machine with
 * crafted device frames (version handshake, SYN/SYNACK, data both ways, FIN
 * close, and an RST abort) and asserts every transition and emitted frame.
 * No USB, no device -- the "device" is byte arrays we hand to cpl_mux_feed().
 */
#include "usbmux_conn.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define TCP_FIN 0x01u
#define TCP_SYN 0x02u
#define TCP_RST 0x04u
#define TCP_ACK 0x10u

static uint8_t g_last[70000];
static size_t g_last_len;
static int g_writes;
static int g_closed;

static uint16_t r16(const uint8_t *p){ return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t r32(const uint8_t *p)
{ return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | p[3]; }
static void w16(uint8_t *p, uint16_t v){ p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void w32(uint8_t *p, uint32_t v)
{ p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16); p[2]=(uint8_t)(v>>8); p[3]=(uint8_t)v; }

static int mock_write(void *ctx, const uint8_t *buf, size_t n, uint32_t to)
{ (void)ctx; (void)to; memcpy(g_last, buf, n); g_last_len = n; ++g_writes; return 0; }
static void mock_close(void *ctx){ (void)ctx; g_closed = 1; }

/* Accessors into the last frame the manager wrote. */
static uint32_t tx_proto(void){ return r32(g_last); }
static uint8_t  tx_tcp_flags(void){ return g_last[16 + 13]; }
static uint16_t tx_tcp_sport(void){ return r16(g_last + 16); }
static uint16_t tx_tcp_dport(void){ return r16(g_last + 18); }
static uint32_t tx_tcp_seq(void){ return r32(g_last + 16 + 4); }
static uint32_t tx_tcp_ack(void){ return r32(g_last + 16 + 8); }
static const uint8_t *tx_tcp_payload(void){ return g_last + 16 + 20; }
static size_t tx_tcp_paylen(void){ return g_last_len - 16 - 20; }

static uint16_t g_devseq;

static size_t dev_version(uint8_t *o)
{ memset(o, 0, 20); w32(o + 4, 20); w32(o + 8, 2); w16(o + 12, g_devseq++); return 20; }

static size_t dev_tcp(uint8_t *o, uint16_t sport, uint16_t dport, uint32_t seq,
                      uint32_t ack, uint8_t flags, uint16_t win,
                      const uint8_t *data, size_t dlen)
{
    uint8_t *t = o + 16;
    size_t total = 16u + 20u + dlen;
    memset(o, 0, 16u + 20u);
    w32(o, 6); w32(o + 4, (uint32_t)total); w32(o + 8, 0xfacefaceUL);
    w16(o + 12, g_devseq++);
    w16(t, sport); w16(t + 2, dport); w32(t + 4, seq); w32(t + 8, ack);
    t[12] = 0x50u; t[13] = flags; w16(t + 14, win);
    if (dlen) memcpy(t + 20, data, dlen);
    return total;
}

/* Bring a fresh connection all the way to OPEN. src 0x8000 -> lockdown 62078,
 * host ISN 1000, device ISN 5000. */
static void open_connection(cpl_mux_conn *s, uint64_t *t)
{
    static cpl_mux_transport tr;
    uint8_t dev[64];
    size_t n;
    tr.context = NULL; tr.write_all = mock_write; tr.close_transport = mock_close;
    tr.diagnostic = NULL;
    g_devseq = 0; g_writes = 0; g_closed = 0;
    assert(cpl_mux_init(s, &tr) == CPL_MUX_OK);

    assert(cpl_mux_start(s, (*t)++, 2000) == CPL_MUX_OK);
    assert(tx_proto() == 0 && g_last_len == 20);          /* version packet */

    n = dev_version(dev);
    assert(cpl_mux_feed(s, dev, n, (*t)++) == CPL_MUX_OK);
    assert(tx_proto() == 2 && g_last[16] == 7);            /* SETUP reply */

    assert(cpl_mux_connect(s, 0x8000u, 62078u, 1000u, (*t)++, 2000) == CPL_MUX_OK);
    assert(tx_proto() == 6 && tx_tcp_flags() == TCP_SYN);
    assert(tx_tcp_sport() == 0x8000u && tx_tcp_dport() == 62078u);
    assert(tx_tcp_seq() == 1000u);

    n = dev_tcp(dev, 62078u, 0x8000u, 5000u, 1001u, TCP_SYN | TCP_ACK, 8192u, NULL, 0);
    assert(cpl_mux_feed(s, dev, n, (*t)++) == CPL_MUX_OK);
    assert(tx_tcp_flags() == TCP_ACK && tx_tcp_seq() == 1001u && tx_tcp_ack() == 5001u);
}

static void test_happy_path(void)
{
    cpl_mux_conn s;
    uint64_t t = 1;
    uint8_t dev[64];
    uint8_t out[64];
    size_t n, accepted = 0, received = 0;

    open_connection(&s, &t);

    /* Send "hello"; it goes out as one ACK data segment, seq 1001. */
    assert(cpl_mux_send(&s, (const uint8_t *)"hello", 5, &accepted, t++) == CPL_MUX_OK);
    assert(accepted == 5 && tx_tcp_flags() == TCP_ACK);
    assert(tx_tcp_seq() == 1001u && tx_tcp_paylen() == 5);
    assert(memcmp(tx_tcp_payload(), "hello", 5) == 0);

    /* Device ACKs our data (no payload, no reply expected). */
    n = dev_tcp(dev, 62078u, 0x8000u, 5001u, 1006u, TCP_ACK, 8192u, NULL, 0);
    g_writes = 0;
    assert(cpl_mux_feed(&s, dev, n, t++) == CPL_MUX_OK);
    assert(g_writes == 0);

    /* Device sends "world"; we store it and ACK (ack advances to 5006). */
    n = dev_tcp(dev, 62078u, 0x8000u, 5001u, 1006u, TCP_ACK, 8192u,
                (const uint8_t *)"world", 5);
    assert(cpl_mux_feed(&s, dev, n, t++) == CPL_MUX_OK);
    assert(tx_tcp_flags() == TCP_ACK && tx_tcp_ack() == 5006u);

    /* Drain it. */
    assert(cpl_mux_receive(&s, out, sizeof(out), &received, t++) == CPL_MUX_OK);
    assert(received == 5 && memcmp(out, "world", 5) == 0);

    /* Active close: FIN|ACK out, then device FIN|ACK closes us. */
    assert(cpl_mux_close(&s, t++) == CPL_MUX_OK);
    assert(tx_tcp_flags() == (TCP_FIN | TCP_ACK) && tx_tcp_seq() == 1006u);

    n = dev_tcp(dev, 62078u, 0x8000u, 5006u, 1007u, TCP_FIN | TCP_ACK, 8192u, NULL, 0);
    assert(cpl_mux_feed(&s, dev, n, t++) == CPL_MUX_OK);
    assert(g_closed == 1);

    cpl_mux_clear(&s);
    printf("usbmux_conn happy-path OK\n");
}

static void test_rst_abort(void)
{
    cpl_mux_conn s;
    uint64_t t = 1;
    uint8_t dev[64];
    size_t n;

    open_connection(&s, &t);
    /* Device resets mid-session. */
    n = dev_tcp(dev, 62078u, 0x8000u, 5001u, 1001u, TCP_RST | TCP_ACK, 0u, NULL, 0);
    assert(cpl_mux_feed(&s, dev, n, t++) == CPL_MUX_PEER_RESET);
    assert(g_closed == 1);
    cpl_mux_clear(&s);
    printf("usbmux_conn rst-abort OK\n");
}

static void test_guards(void)
{
    cpl_mux_conn s;
    cpl_mux_transport tr;
    size_t accepted = 0;
    tr.context = NULL; tr.write_all = mock_write; tr.close_transport = mock_close;
    tr.diagnostic = NULL;
    assert(cpl_mux_init(&s, &tr) == CPL_MUX_OK);
    /* connect before READY, send before OPEN, regressing clock. */
    assert(cpl_mux_connect(&s, 0x8000u, 62078u, 1, 1, 2000) == CPL_MUX_BAD_STATE);
    assert(cpl_mux_send(&s, (const uint8_t *)"x", 1, &accepted, 2) == CPL_MUX_BAD_STATE);
    assert(cpl_mux_start(&s, 2, 2000) == CPL_MUX_OK);
    assert(cpl_mux_tick(&s, 1) == CPL_MUX_BAD_ARGUMENT); /* clock went backwards */
    cpl_mux_clear(&s);
    printf("usbmux_conn guards OK\n");
}

int main(void)
{
    test_happy_path();
    test_rst_abort();
    test_guards();
    printf("cpl usbmux_conn self-test OK\n");
    return 0;
}
