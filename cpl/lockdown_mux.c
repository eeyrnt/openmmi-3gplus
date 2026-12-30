/* SPDX-License-Identifier: GPL-3.0-only
 * See lockdown_mux.h. Bridges cpl_mux_conn (feed/drain + external USB pump) to
 * lockdown_client's blocking read/write transport.
 */
#include "lockdown_mux.h"

static int map_mux(cpl_mux_conn *m)
{
    /* A terminal mux state becomes a transport error. */
    if (m->state == CPL_MUX_CLOSED) return LOCKDOWN_MUX_CLOSED;
    if (m->state == CPL_MUX_FAILED) return LOCKDOWN_MUX_CLOSED;
    return LOCKDOWN_MUX_IO;
}

int lockdown_mux_open(lockdown_mux *lm, uint16_t source_port,
                      uint16_t destination_port, uint32_t initial_sequence)
{
    uint64_t start, now;
    int rc;
    if (!lm || !lm->mux || !lm->pump || !lm->now || !lm->timeout_ms)
        return LOCKDOWN_MUX_ARG;
    start = lm->now(lm->io);
    rc = cpl_mux_start(lm->mux, start, lm->timeout_ms);
    if (rc != CPL_MUX_OK) return map_mux(lm->mux);
    /* Pump until the version exchange completes (READY). */
    while (lm->mux->state != CPL_MUX_READY) {
        if (lm->mux->state == CPL_MUX_FAILED || lm->mux->state == CPL_MUX_CLOSED)
            return map_mux(lm->mux);
        if (lm->pump(lm->io, lm->mux, lm->now(lm->io)) < 0) return LOCKDOWN_MUX_IO;
        now = lm->now(lm->io);
        if (now - start > lm->timeout_ms) return LOCKDOWN_MUX_TIMEOUT;
    }
    rc = cpl_mux_connect(lm->mux, source_port, destination_port,
                         initial_sequence, lm->now(lm->io), lm->timeout_ms);
    if (rc != CPL_MUX_OK) return map_mux(lm->mux);
    start = lm->now(lm->io);
    while (lm->mux->state != CPL_MUX_OPEN) {
        if (lm->mux->state == CPL_MUX_FAILED || lm->mux->state == CPL_MUX_CLOSED)
            return map_mux(lm->mux);
        if (lm->pump(lm->io, lm->mux, lm->now(lm->io)) < 0) return LOCKDOWN_MUX_IO;
        now = lm->now(lm->io);
        if (now - start > lm->timeout_ms) return LOCKDOWN_MUX_TIMEOUT;
    }
    return LOCKDOWN_MUX_OK;
}

/* lockdown_transport.write: 0 = all sent, <0 = error. */
static int lm_write(void *ctx, const uint8_t *buf, size_t n)
{
    lockdown_mux *lm = ctx;
    uint64_t start = lm->now(lm->io);
    size_t off = 0, accepted;
    int rc;
    while (off < n) {
        rc = cpl_mux_send(lm->mux, buf + off, n - off, &accepted, lm->now(lm->io));
        if (rc == CPL_MUX_OK) {
            off += accepted;
            if (off == n) return 0;
            /* A segment went out; the manager allows one unacked segment, so
             * pump until the device ACK frees the window for the next one. */
        } else if (rc != CPL_MUX_AGAIN) {
            return LOCKDOWN_MUX_IO;
        }
        if (lm->pump(lm->io, lm->mux, lm->now(lm->io)) < 0) return LOCKDOWN_MUX_IO;
        if (lm->now(lm->io) - start > lm->timeout_ms) return LOCKDOWN_MUX_TIMEOUT;
    }
    return 0;
}

/* lockdown_transport.read: >0 = bytes, 0 = EOF, <0 = error. */
static int lm_read(void *ctx, uint8_t *buf, size_t cap)
{
    lockdown_mux *lm = ctx;
    uint64_t start = lm->now(lm->io);
    size_t got;
    int rc;
    for (;;) {
        rc = cpl_mux_receive(lm->mux, buf, cap, &got, lm->now(lm->io));
        if (rc == CPL_MUX_OK && got) return (int)got;
        if (rc == CPL_MUX_EOF) return 0;
        if (rc != CPL_MUX_AGAIN && rc != CPL_MUX_OK) return LOCKDOWN_MUX_IO;
        if (lm->pump(lm->io, lm->mux, lm->now(lm->io)) < 0) return LOCKDOWN_MUX_IO;
        if (lm->now(lm->io) - start > lm->timeout_ms) return LOCKDOWN_MUX_TIMEOUT;
    }
}

void lockdown_mux_bind(lockdown_mux *lm, lockdown_transport *t)
{
    t->ctx = lm;
    t->read = lm_read;
    t->write = lm_write;
    /* pair and start_tls are left for the caller (crypto seams). */
}
