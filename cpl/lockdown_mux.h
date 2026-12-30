/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/lockdown_mux -- bridges the usbmux connection manager (cpl/usbmux_conn,
 * a feed/drain state machine the caller pumps with USB reads) to the blocking
 * byte transport that cpl/lockdown_client expects (lockdown_transport, with
 * read/write). It opens the mux connection to a service port (version handshake
 * + TCP connect), then exposes read/write that drive the mux and pump USB until
 * each call makes progress or the budget expires.
 *
 * This is the glue that the reference ports put in phone.c; here it is a pure
 * adapter with the USB read owned by a caller-supplied pump seam, so it is
 * host-testable (test_lockdown_mux.c drives it against a mock device). pair()
 * and start_tls() stay the caller's crypto seams on the lockdown_transport.
 */
#ifndef CPL_LOCKDOWN_MUX_H
#define CPL_LOCKDOWN_MUX_H

#include <stddef.h>
#include <stdint.h>
#include "usbmux_conn.h"
#include "lockdown_client.h"

enum {
    LOCKDOWN_MUX_OK = 0,
    LOCKDOWN_MUX_ARG = -1,
    LOCKDOWN_MUX_IO = -2,       /* pump or mux transport failure */
    LOCKDOWN_MUX_TIMEOUT = -3,  /* budget expired with no progress */
    LOCKDOWN_MUX_CLOSED = -4    /* mux failed or closed under us */
};

typedef struct {
    cpl_mux_conn *mux;
    void *io;
    /* Do one USB IN read and feed it to the mux with cpl_mux_feed(now). Return
     * 0 on success (feeding zero or more bytes is fine), <0 fatal. Must not
     * block longer than a short poll; feeding 0 bytes still advances deadlines. */
    int (*pump)(void *io, cpl_mux_conn *mux, uint64_t now);
    /* Monotonic milliseconds. Must advance so the budget can expire. */
    uint64_t (*now)(void *io);
    uint32_t timeout_ms;        /* per open/read/write budget */
} lockdown_mux;

/* Open the mux connection to destination_port (version handshake + TCP connect),
 * pumping until OPEN. source_port/initial_sequence as for cpl_mux_connect.
 * Returns LOCKDOWN_MUX_OK or a negative LOCKDOWN_MUX_* code. */
int lockdown_mux_open(lockdown_mux *lm, uint16_t source_port,
                      uint16_t destination_port, uint32_t initial_sequence);

/* Fill t->ctx/read/write to drive this adapter. Leaves t->pair and
 * t->start_tls for the caller to set (the crypto seams). */
void lockdown_mux_bind(lockdown_mux *lm, lockdown_transport *t);

#endif
