/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/usbmux_conn -- usbmux TCP-over-USB connection manager: the state machine
 * that opens one virtual TCP connection to an iPhone service port (e.g. lockdown
 * 62078) over the CarPlay bulk endpoints, as a single serialized USBMUX v2 byte
 * stream. This is the transport that cpl/lockdown_client.c sits on.
 *
 * Adapted from the proven DiPlay lineage (GPL-3.0): johnsonliu51/audi-mmi3g-
 * research r11/port/protocol/usbmux_session.c + usbmux_codec.c, itself a C port
 * of DiPlay Iap2UsbMuxHost.kt / UsbMuxFrameBuffer.kt (commit 858a7ee8). That
 * code produced a live CarPlay picture on a real MMI 3G+, so the wire framing,
 * sequence accounting and device-reply quirks here are kept EXACTLY. The 16-byte
 * mux-header codec is inlined (unlike our host-only cpl/usbmux_frame.c, this
 * models the device reply magic 0xfaceface, the version word and reply padding).
 *
 * Pure state machine: no USB, threads, malloc, sockets, TLS or platform clock.
 * The caller owns USB reads and delivers them via cpl_mux_feed(); the caller's
 * write_all callback owns the USB write and enforces its own timeout. Host-tested
 * in test_usbmux_conn.c against crafted device frames.
 */
#ifndef CPL_USBMUX_CONN_H
#define CPL_USBMUX_CONN_H

#include <stddef.h>
#include <stdint.h>

#define CPL_MUX_FRAME_CAP   65540u
#define CPL_MUX_STREAM_CAP  16384u
#define CPL_MUX_TX_CAP      (16u + 20u + 16384u)
#define CPL_MUX_LOCKDOWN_PORT 62078u

typedef enum {
    CPL_MUX_IDLE, CPL_MUX_WAIT_VERSION, CPL_MUX_READY, CPL_MUX_SYN_SENT,
    CPL_MUX_OPEN, CPL_MUX_FIN_WAIT_1, CPL_MUX_FIN_WAIT_2,
    CPL_MUX_CLOSING, CPL_MUX_LAST_ACK, CPL_MUX_CLOSED, CPL_MUX_FAILED
} cpl_mux_state;

typedef enum {
    CPL_MUX_OK = 0,
    CPL_MUX_AGAIN = 1,
    CPL_MUX_EOF = 2,
    CPL_MUX_BAD_ARGUMENT = -1,
    CPL_MUX_BAD_STATE = -2,
    CPL_MUX_IO_ERROR = -3,
    CPL_MUX_PROTOCOL_ERROR = -4,
    CPL_MUX_TIMEOUT = -5,
    CPL_MUX_RX_OVERFLOW = -6,
    CPL_MUX_PEER_RESET = -7,
    CPL_MUX_ABORTED = -8
} cpl_mux_result;

/* These callbacks must not call back into the same connection.
 * write_all: 0 only after ALL bytes have been transferred; nonzero is fatal.
 * It must enforce timeout_ms internally, including short USB writes.
 * close_transport: called once at final close/failure, not at local FIN.
 * diagnostic: event name + two integers only, never stream/identity payload.
 * USB reads are owned by the caller and delivered through cpl_mux_feed().
 */
typedef struct {
    void *context;
    int (*write_all)(void *, const uint8_t *, size_t, uint32_t timeout_ms);
    void (*close_transport)(void *);
    void (*diagnostic)(void *, const char *event, uint32_t a, uint32_t b);
} cpl_mux_transport;

/* ~97 KiB; allocate off a small QNX thread stack. Fields are private; the caller
 * serializes all access. No malloc/thread/USB/socket/TLS/clock dependency.
 */
typedef struct {
    cpl_mux_transport transport;
    cpl_mux_state state;
    int failure;
    uint64_t last_now_ms, deadline_ms;
    uint32_t write_timeout_ms, acknowledgement_timeout_ms, close_timeout_ms;
    uint32_t send_unacknowledged, send_next, receive_next;
    uint32_t initial_send_sequence, initial_peer_sequence;
    uint16_t source_port, destination_port, mux_sequence, mux_acknowledgement;
    uint16_t peer_window;
    unsigned stale_frames, padding_reports;
    int transport_closed, optional_padding, peer_eof;
    size_t frame_length, stream_length;
    uint8_t frame_bytes[CPL_MUX_FRAME_CAP];
    uint8_t stream_bytes[CPL_MUX_STREAM_CAP];
    uint8_t tx_bytes[CPL_MUX_TX_CAP];
} cpl_mux_conn;

/* All times are milliseconds from one monotonic clock. Call cpl_mux_tick() at
 * least once per read timeout to make the handshake/ACK/close deadlines fire.
 * A regressing clock is rejected without changing state.
 */
int cpl_mux_init(cpl_mux_conn *, const cpl_mux_transport *);
int cpl_mux_start(cpl_mux_conn *, uint64_t now_ms, uint32_t timeout_ms);
int cpl_mux_connect(cpl_mux_conn *, uint16_t source_port,
                    uint16_t destination_port, uint32_t initial_sequence,
                    uint64_t now_ms, uint32_t timeout_ms);
int cpl_mux_feed(cpl_mux_conn *, const uint8_t *, size_t, uint64_t now_ms);
int cpl_mux_tick(cpl_mux_conn *, uint64_t now_ms);
/* One segment per call, max 16 KiB, limited by the peer window. accepted may be
 * shorter than length. No user data is copied on AGAIN. Only one data segment
 * may be unacknowledged; there are no retransmissions.
 */
int cpl_mux_send(cpl_mux_conn *, const uint8_t *, size_t,
                 size_t *accepted, uint64_t now_ms);
/* Drain accepted stream data. AGAIN = none yet; EOF = no more. When OPEN,
 * draining also advertises newly freed receive window. received stays valid even
 * if sending that window update then fails.
 */
int cpl_mux_receive(cpl_mux_conn *, uint8_t *, size_t,
                    size_t *received, uint64_t now_ms);
int cpl_mux_close(cpl_mux_conn *, uint64_t now_ms);
int cpl_mux_abort(cpl_mux_conn *, uint64_t now_ms);
/* Mandatory final cleanup, even on failure. Closes once and erases buffers.
 * After clear(), only init() is legal, and that needs a NEW transport.
 */
void cpl_mux_clear(cpl_mux_conn *);

#endif
