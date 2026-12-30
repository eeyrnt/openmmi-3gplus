/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for cpl/lockdown_mux: a mock "device" that speaks the mux wire
 * (version reply, SYN|ACK, data ACKs) and echoes any stream payload back, so we
 * can prove the adapter opens the connection and bridges blocking read/write to
 * the mux's feed/drain + pump model. No USB, no real lockdown.
 */
#include "lockdown_mux.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define TCP_FIN 0x01u
#define TCP_SYN 0x02u
#define TCP_ACK 0x10u

static uint16_t r16(const uint8_t *p){ return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t r32(const uint8_t *p)
{ return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | p[3]; }
static void w16(uint8_t *p, uint16_t v){ p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void w32(uint8_t *p, uint32_t v)
{ p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16); p[2]=(uint8_t)(v>>8); p[3]=(uint8_t)v; }

/* Mock device state. */
static uint8_t g_rx[4096];        /* bytes queued for the manager to read */
static size_t g_rxlen;
static uint16_t g_devmuxseq;
static uint16_t g_host_src, g_host_dst;
static uint32_t g_dev_seq = 5000; /* device TCP sequence (ISN) */
static uint64_t g_clock;

static void rx_append(const uint8_t *b, size_t n)
{ assert(g_rxlen + n <= sizeof(g_rx)); memcpy(g_rx + g_rxlen, b, n); g_rxlen += n; }

static void dev_version(void)
{
    uint8_t o[20];
    memset(o, 0, sizeof(o));
    w32(o + 4, 20); w32(o + 8, 2); w16(o + 12, g_devmuxseq++);
    rx_append(o, 20);
}

static void dev_tcp(uint32_t seq, uint32_t ack, uint8_t flags,
                    const uint8_t *data, size_t dlen)
{
    uint8_t o[16 + 20 + 256];
    uint8_t *t = o + 16;
    size_t total = 16u + 20u + dlen;
    assert(dlen <= 256);
    memset(o, 0, 16u + 20u);
    w32(o, 6); w32(o + 4, (uint32_t)total); w32(o + 8, 0xfacefaceUL);
    w16(o + 12, g_devmuxseq++);
    w16(t, g_host_dst); w16(t + 2, g_host_src);   /* device src = our dst */
    w32(t + 4, seq); w32(t + 8, ack);
    t[12] = 0x50u; t[13] = flags; w16(t + 14, 8192u);
    if (dlen) memcpy(t + 20, data, dlen);
    rx_append(o, total);
}

/* Transport write_all: react to each frame the manager emits. */
static int mock_write(void *ctx, const uint8_t *buf, size_t n, uint32_t to)
{
    uint32_t proto;
    (void)ctx; (void)to;
    proto = r32(buf);
    if (proto == 0u) { dev_version(); return 0; }          /* version -> reply */
    if (proto == 2u) return 0;                             /* SETUP -> ignore  */
    if (proto == 6u) {
        const uint8_t *t = buf + 16;
        uint8_t flags = t[13];
        uint32_t hseq = r32(t + 4);
        size_t paylen = n - 16u - 20u;
        if (flags & TCP_SYN) {                             /* connect SYN */
            g_host_src = r16(t);                           /* host src port */
            g_host_dst = r16(t + 2);                       /* -> our service port */
            dev_tcp(g_dev_seq, hseq + 1u, TCP_SYN | TCP_ACK, NULL, 0);
            ++g_dev_seq;                                   /* SYN consumes one */
        } else if (paylen > 0) {                           /* host data -> ACK + echo */
            dev_tcp(g_dev_seq, hseq + (uint32_t)paylen, TCP_ACK, t + 20, paylen);
            g_dev_seq += (uint32_t)paylen;
        } else if (flags & TCP_FIN) {
            dev_tcp(g_dev_seq, hseq + 1u, TCP_FIN | TCP_ACK, NULL, 0);
        }
        /* bare ACK: nothing to send */
        return 0;
    }
    return 0;
}

static void mock_close(void *ctx){ (void)ctx; }

static int mock_pump(void *io, cpl_mux_conn *mux, uint64_t now)
{
    (void)io;
    if (g_rxlen) {
        int rc = cpl_mux_feed(mux, g_rx, g_rxlen, now);
        g_rxlen = 0;
        if (rc != CPL_MUX_OK) return -1;
        return 0;
    }
    return cpl_mux_feed(mux, NULL, 0, now) == CPL_MUX_OK ? 0 : -1;  /* tick only */
}

static uint64_t mock_now(void *io){ (void)io; return ++g_clock; }

int main(void)
{
    cpl_mux_conn mux;
    cpl_mux_transport tr;
    lockdown_mux lm;
    lockdown_transport t;
    uint8_t buf[32];
    int got;

    tr.context = NULL; tr.write_all = mock_write;
    tr.close_transport = mock_close; tr.diagnostic = NULL;
    assert(cpl_mux_init(&mux, &tr) == CPL_MUX_OK);

    lm.mux = &mux; lm.io = NULL; lm.pump = mock_pump;
    lm.now = mock_now; lm.timeout_ms = 1000000u;

    assert(lockdown_mux_open(&lm, 0x8000u, 62078u, 1000u) == LOCKDOWN_MUX_OK);
    assert(mux.state == CPL_MUX_OPEN);

    memset(&t, 0, sizeof(t));
    lockdown_mux_bind(&lm, &t);
    assert(t.ctx == &lm && t.read && t.write);
    assert(t.start_tls == NULL && t.pair == NULL); /* bind leaves the crypto seams */

    /* A lockdown request round-trips: write goes out, the echo comes back. */
    assert(t.write(t.ctx, (const uint8_t *)"PING", 4) == 0);
    got = t.read(t.ctx, buf, sizeof(buf));
    assert(got == 4 && memcmp(buf, "PING", 4) == 0);

    cpl_mux_clear(&mux);
    printf("cpl lockdown_mux self-test OK\n");
    return 0;
}
