/*
 * lockdown client, host side: the state machine that drives the iPhone's
 * lockdown handshake and hands back the carkit service port. It ties the
 * layers below it together -- lockdown_frame (length prefix) and lockdown_plist
 * (request/reply content) -- over a caller-supplied byte transport, and runs:
 *
 *   [pair] -> QueryType -> StartSession -> [TLS if EnableSessionSSL]
 *          -> StartService(service) -> service port
 *
 * The transport, pairing and TLS are seams, not policy. On the car the caller
 * supplies a transport backed by the usbmux connection to port 62078, a pair()
 * that runs the MFi/Curve25519 pairing, and a start_tls() that upgrades the
 * same transport to TLS once the device asks for it. Those on-car/crypto pieces
 * plug in here; this file is the sequencing, and is host-tested with a mock.
 */
#ifndef CPL_LOCKDOWN_CLIENT_H
#define CPL_LOCKDOWN_CLIENT_H

#include <stddef.h>
#include <stdint.h>

/* Byte transport for the current lockdown stream (usbmux TCP, then TLS after an
 * upgrade). read: >0 bytes, 0 EOF, <0 error. write: 0 = all n written, <0 error.
 * start_tls / pair: 0 ok, non-zero abort; NULL start_tls means TLS is not
 * supported (a device that demands it fails the session); NULL pair assumes the
 * device is already paired. */
typedef struct {
    void *ctx;
    int (*read)(void *ctx, uint8_t *buf, size_t cap);
    int (*write)(void *ctx, const uint8_t *buf, size_t n);
    int (*start_tls)(void *ctx);
    int (*pair)(void *ctx);
} lockdown_transport;

enum {
    LOCKDOWN_CLIENT_OK = 0,
    LOCKDOWN_CLIENT_ARG = -1,     /* bad arguments */
    LOCKDOWN_CLIENT_IO = -2,      /* transport read/write error */
    LOCKDOWN_CLIENT_EOF = -3,     /* device closed the stream */
    LOCKDOWN_CLIENT_PROTO = -4,   /* reply missing/!= expected (binary plist too) */
    LOCKDOWN_CLIENT_DENIED = -5,  /* reply carried an Error */
    LOCKDOWN_CLIENT_NOTLS = -6,   /* device asked for TLS, no start_tls supplied */
    LOCKDOWN_CLIENT_TLS = -7,     /* start_tls failed */
    LOCKDOWN_CLIENT_PAIR = -8,    /* pair failed */
    LOCKDOWN_CLIENT_CAP = -9      /* a request/reply did not fit the buffers */
};

/* Runs the handshake and, on success, writes the service's TCP port to
 * *out_port and returns LOCKDOWN_CLIENT_OK. On any failure returns a negative
 * LOCKDOWN_CLIENT_* and leaves *out_port 0. host_id and system_buid are the
 * client's pairing identifiers; service is e.g. "com.apple.carkit". */
int lockdown_session(lockdown_transport *t, const char *host_id,
                     const char *system_buid, const char *service, int *out_port);

#endif
