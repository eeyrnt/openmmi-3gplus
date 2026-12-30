/*
 * lockdown client state machine. Sequencing follows Apple's lockdown handshake
 * as the DiPlay reference uses it (see lockdown_frame.c provenance). Pure logic
 * over a transport seam; pairing and TLS are caller hooks. Host-tested.
 */
#include "lockdown_client.h"

#include "lockdown_frame.h"
#include "lockdown_plist.h"

#include <string.h>

static int read_full(lockdown_transport *t, uint8_t *buf, size_t n)
{
    size_t off = 0;
    while (off < n) {
        int r = t->read(t->ctx, buf + off, n - off);
        if (r < 0)
            return LOCKDOWN_CLIENT_IO;
        if (r == 0)
            return LOCKDOWN_CLIENT_EOF;
        off += (size_t)r;
    }
    return LOCKDOWN_CLIENT_OK;
}

static int send_plist(lockdown_transport *t, const char *plist, size_t n)
{
    uint8_t out[4096];
    int total = lockdown_build((const uint8_t *)plist, n, out, sizeof out);
    if (total < 0)
        return LOCKDOWN_CLIENT_CAP;
    return t->write(t->ctx, out, (size_t)total) < 0 ? LOCKDOWN_CLIENT_IO : LOCKDOWN_CLIENT_OK;
}

/* Reads one length-prefixed reply into buf, sets *len. */
static int recv_plist(lockdown_transport *t, char *buf, size_t cap, size_t *len)
{
    uint8_t hdr[LOCKDOWN_HDR];
    int rc = read_full(t, hdr, sizeof hdr);
    if (rc != LOCKDOWN_CLIENT_OK)
        return rc;
    size_t l = ((size_t)hdr[0] << 24) | ((size_t)hdr[1] << 16) |
               ((size_t)hdr[2] << 8) | hdr[3];
    if (!l || l > LOCKDOWN_MAX)
        return LOCKDOWN_CLIENT_PROTO;
    if (l > cap)
        return LOCKDOWN_CLIENT_CAP;
    rc = read_full(t, (uint8_t *)buf, l);
    if (rc != LOCKDOWN_CLIENT_OK)
        return rc;
    *len = l;
    return LOCKDOWN_CLIENT_OK;
}

/* Send req (already built, length n), then receive the reply into rep (rn). */
static int exchange(lockdown_transport *t, const char *req, size_t n,
                    char *rep, size_t cap, size_t *rn)
{
    int rc = send_plist(t, req, n);
    if (rc != LOCKDOWN_CLIENT_OK)
        return rc;
    return recv_plist(t, rep, cap, rn);
}

int lockdown_session(lockdown_transport *t, const char *host_id,
                     const char *system_buid, const char *service, int *out_port)
{
    char req[1024], rep[8192], s[128];
    size_t rn;
    int rc, n, ssl = 0;
    long port = 0;

    if (!t || !t->read || !t->write || !host_id || !system_buid || !service || !out_port)
        return LOCKDOWN_CLIENT_ARG;
    *out_port = 0;

    if (t->pair && t->pair(t->ctx) != 0)
        return LOCKDOWN_CLIENT_PAIR;

    /* QueryType -> Type must be the lockdown service */
    n = lockdown_req_query_type(req, sizeof req);
    if (n < 0)
        return LOCKDOWN_CLIENT_CAP;
    if ((rc = exchange(t, req, (size_t)n, rep, sizeof rep, &rn)) != LOCKDOWN_CLIENT_OK)
        return rc;
    if (lockdown_plist_string(rep, rn, "Type", s, sizeof s) != 1 ||
        strcmp(s, "com.apple.mobile.lockdown") != 0)
        return LOCKDOWN_CLIENT_PROTO;

    /* StartSession -> maybe upgrade to TLS */
    n = lockdown_req_start_session(host_id, system_buid, req, sizeof req);
    if (n < 0)
        return LOCKDOWN_CLIENT_CAP;
    if ((rc = exchange(t, req, (size_t)n, rep, sizeof rep, &rn)) != LOCKDOWN_CLIENT_OK)
        return rc;
    if (lockdown_plist_string(rep, rn, "Error", s, sizeof s) == 1)
        return LOCKDOWN_CLIENT_DENIED;
    lockdown_plist_bool(rep, rn, "EnableSessionSSL", &ssl);
    if (ssl) {
        if (!t->start_tls)
            return LOCKDOWN_CLIENT_NOTLS;
        if (t->start_tls(t->ctx) != 0)
            return LOCKDOWN_CLIENT_TLS;
    }

    /* StartService -> the carkit port */
    n = lockdown_req_start_service(service, req, sizeof req);
    if (n < 0)
        return LOCKDOWN_CLIENT_CAP;
    if ((rc = exchange(t, req, (size_t)n, rep, sizeof rep, &rn)) != LOCKDOWN_CLIENT_OK)
        return rc;
    if (lockdown_plist_string(rep, rn, "Error", s, sizeof s) == 1)
        return LOCKDOWN_CLIENT_DENIED;
    if (lockdown_plist_integer(rep, rn, "Port", &port) != 1 || port <= 0 || port > 65535)
        return LOCKDOWN_CLIENT_PROTO;

    *out_port = (int)port;
    return LOCKDOWN_CLIENT_OK;
}
