/* SPDX-License-Identifier: GPL-3.0-only
 * See lockdown_pairing.h. GetValue -> generate pair record -> Pair -> EscrowBag,
 * over an open lockdown byte transport. Requests go out as XML; replies are read
 * as binary plist (cpl/bplist) with an XML fallback. No new dependency: base64
 * and the field readers are the few lines below.
 */
#include "lockdown_pairing.h"

#include "lockdown_frame.h"
#include "bplist.h"

#include <stdio.h>
#include <string.h>

#define PAIRING_REQ_CAP 24576u
#define PAIRING_REP_CAP 8192u

/* ---- base64 (RFC 4648) ------------------------------------------------- */

static const char B64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int base64_encode(const uint8_t *in, size_t n, char *out, size_t cap)
{
    size_t o = 0, i = 0;
    if (((n + 2) / 3) * 4 + 1 > cap)
        return -1;
    while (i + 3 <= n) {
        uint32_t v = ((uint32_t)in[i] << 16) | ((uint32_t)in[i + 1] << 8) | in[i + 2];
        out[o++] = B64[(v >> 18) & 63]; out[o++] = B64[(v >> 12) & 63];
        out[o++] = B64[(v >> 6) & 63];  out[o++] = B64[v & 63];
        i += 3;
    }
    if (n - i == 1) {
        uint32_t v = (uint32_t)in[i] << 16;
        out[o++] = B64[(v >> 18) & 63]; out[o++] = B64[(v >> 12) & 63];
        out[o++] = '='; out[o++] = '=';
    } else if (n - i == 2) {
        uint32_t v = ((uint32_t)in[i] << 16) | ((uint32_t)in[i + 1] << 8);
        out[o++] = B64[(v >> 18) & 63]; out[o++] = B64[(v >> 12) & 63];
        out[o++] = B64[(v >> 6) & 63];  out[o++] = '=';
    }
    out[o] = '\0';
    return (int)o;
}

static int b64val(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

/* Decode base64, skipping whitespace and '='. 0 on success, -1 on a bad char
 * or overflow. */
static int base64_decode(const uint8_t *in, size_t n, uint8_t *out, size_t cap,
                         size_t *outlen)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0, i;
    for (i = 0; i < n; i++) {
        int c = in[i], v;
        if (c == '=' || c == '\n' || c == '\r' || c == ' ' || c == '\t')
            continue;
        v = b64val(c);
        if (v < 0)
            return -1;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o >= cap)
                return -1;
            out[o++] = (uint8_t)((acc >> bits) & 0xFF);
        }
    }
    *outlen = o;
    return 0;
}

/* ---- reply reading ----------------------------------------------------- */

/* First occurrence of NUL-terminated needle in haystack[0..hl). */
static const uint8_t *find_sub(const uint8_t *h, size_t hl, const char *needle)
{
    size_t nl = strlen(needle), i;
    if (nl == 0 || nl > hl)
        return NULL;
    for (i = 0; i + nl <= hl; i++)
        if (memcmp(h + i, needle, nl) == 0)
            return h + i;
    return NULL;
}

/* XML path: <key>KEY</key> ... <data>BASE64</data>. */
static int xml_data(const uint8_t *buf, size_t len, const char *key,
                    uint8_t *out, size_t outcap, size_t *outlen)
{
    char tag[96];
    const uint8_t *p, *d, *e;
    size_t rem;
    if ((size_t)snprintf(tag, sizeof tag, "<key>%s</key>", key) >= sizeof tag)
        return LOCKDOWN_PAIRING_PROTO;
    p = find_sub(buf, len, tag);
    if (!p)
        return LOCKDOWN_PAIRING_PROTO;
    rem = len - (size_t)(p - buf);
    d = find_sub(p, rem, "<data>");
    if (!d)
        return LOCKDOWN_PAIRING_PROTO;
    d += 6;
    rem = len - (size_t)(d - buf);
    e = find_sub(d, rem, "</data>");
    if (!e)
        return LOCKDOWN_PAIRING_PROTO;
    if (base64_decode(d, (size_t)(e - d), out, outcap, outlen) != 0)
        return LOCKDOWN_PAIRING_PROTO;
    return LOCKDOWN_PAIRING_OK;
}

/* Read a DATA/STRING field from a lockdown reply (binary plist or XML). The
 * bytes are copied raw into out (for DevicePublicKey that is the PEM itself). */
static int reply_data(const uint8_t *buf, size_t len, const char *key,
                      uint8_t *out, size_t outcap, size_t *outlen)
{
    if (bplist_is_binary(buf, len)) {
        const uint8_t *v;
        size_t n;
        int type;
        if (bplist_dict_get(buf, len, key, &type, &v, &n, NULL) != BPLIST_OK)
            return LOCKDOWN_PAIRING_PROTO;
        if (type != BPLIST_DATA && type != BPLIST_STRING)
            return LOCKDOWN_PAIRING_PROTO;
        if (n > outcap)
            return LOCKDOWN_PAIRING_PROTO;
        memcpy(out, v, n);
        *outlen = n;
        return LOCKDOWN_PAIRING_OK;
    }
    return xml_data(buf, len, key, out, outcap, outlen);
}

static int reply_has_error(const uint8_t *buf, size_t len)
{
    if (bplist_is_binary(buf, len))
        return bplist_dict_get(buf, len, "Error", NULL, NULL, NULL, NULL) == BPLIST_OK;
    return find_sub(buf, len, "<key>Error</key>") != NULL;
}

/* ---- framed transport I/O (mirrors lockdown_client) -------------------- */

static int read_full(lockdown_transport *t, uint8_t *b, size_t n)
{
    size_t off = 0;
    while (off < n) {
        int r = t->read(t->ctx, b + off, n - off);
        if (r <= 0)
            return LOCKDOWN_PAIRING_IO;
        off += (size_t)r;
    }
    return LOCKDOWN_PAIRING_OK;
}

static int send_frame(lockdown_transport *t, const uint8_t *payload, size_t plen)
{
    uint8_t frame[LOCKDOWN_HDR + PAIRING_REQ_CAP];
    int total = lockdown_build(payload, plen, frame, sizeof frame);
    if (total < 0)
        return LOCKDOWN_PAIRING_PROTO;
    return t->write(t->ctx, frame, (size_t)total) < 0 ? LOCKDOWN_PAIRING_IO
                                                      : LOCKDOWN_PAIRING_OK;
}

static int recv_frame(lockdown_transport *t, uint8_t *rep, size_t cap, size_t *rn)
{
    uint8_t hdr[LOCKDOWN_HDR];
    size_t l;
    int rc = read_full(t, hdr, sizeof hdr);
    if (rc != LOCKDOWN_PAIRING_OK)
        return rc;
    l = ((size_t)hdr[0] << 24) | ((size_t)hdr[1] << 16) |
        ((size_t)hdr[2] << 8) | hdr[3];
    if (!l || l > cap || l > LOCKDOWN_MAX)
        return LOCKDOWN_PAIRING_PROTO;
    rc = read_full(t, rep, l);
    if (rc != LOCKDOWN_PAIRING_OK)
        return rc;
    *rn = l;
    return LOCKDOWN_PAIRING_OK;
}

/* ---- request building -------------------------------------------------- */

static const char GET_DEVICE_PUBKEY[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<plist version=\"1.0\"><dict>"
    "<key>Request</key><string>GetValue</string>"
    "<key>Key</key><string>DevicePublicKey</string>"
    "</dict></plist>";

static int build_pair_request(const lockdown_pairing *lp,
                              const lockdown_pair_record *rec,
                              char *out, size_t cap)
{
    char dev[LOCKDOWN_PEM_CAP * 2], host[LOCKDOWN_PEM_CAP * 2], root[LOCKDOWN_PEM_CAP * 2];
    int n;
    if (base64_encode((const uint8_t *)rec->device_cert, rec->device_cert_len, dev, sizeof dev) < 0 ||
        base64_encode((const uint8_t *)rec->host_cert, rec->host_cert_len, host, sizeof host) < 0 ||
        base64_encode((const uint8_t *)rec->root_cert, rec->root_cert_len, root, sizeof root) < 0)
        return -1;
    n = snprintf(out, cap,
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<plist version=\"1.0\"><dict>"
        "<key>Request</key><string>Pair</string>"
        "<key>PairRecord</key><dict>"
        "<key>DeviceCertificate</key><data>%s</data>"
        "<key>HostCertificate</key><data>%s</data>"
        "<key>RootCertificate</key><data>%s</data>"
        "<key>HostID</key><string>%s</string>"
        "<key>SystemBUID</key><string>%s</string>"
        "</dict>"
        "<key>PairingOptions</key><dict>"
        "<key>ExtendedPairingErrors</key><true/></dict>"
        "</dict></plist>",
        dev, host, root, rec->host_id, lp->system_buid);
    if (n < 0 || (size_t)n >= cap)
        return -1;
    return n;
}

/* ---- the exchange ------------------------------------------------------ */

int lockdown_pairing_run(lockdown_pairing *lp)
{
    char payload[PAIRING_REQ_CAP];
    uint8_t rep[PAIRING_REP_CAP];
    uint8_t pubkey[LOCKDOWN_PEM_CAP];
    lockdown_pair_record rec;
    size_t rn, pklen = 0;
    int rc, plen;

    if (!lp || !lp->inner || !lp->inner->read || !lp->inner->write || !lp->system_buid)
        return LOCKDOWN_PAIRING_ARG;
    lp->host_id[0] = '\0';
    lp->escrow_len = 0;

    /* 1. GetValue DevicePublicKey */
    rc = send_frame(lp->inner, (const uint8_t *)GET_DEVICE_PUBKEY,
                    sizeof GET_DEVICE_PUBKEY - 1);
    if (rc != LOCKDOWN_PAIRING_OK)
        return rc;
    rc = recv_frame(lp->inner, rep, sizeof rep, &rn);
    if (rc != LOCKDOWN_PAIRING_OK)
        return rc;
    if (reply_has_error(rep, rn))
        return LOCKDOWN_PAIRING_DENIED;
    rc = reply_data(rep, rn, "Value", pubkey, sizeof pubkey, &pklen);
    if (rc != LOCKDOWN_PAIRING_OK)
        return rc;

    /* 2. Generate the pair record from the device's public key. */
    rc = lockdown_pair_record_generate((const char *)pubkey, pklen, lp->system_buid, &rec);
    if (rc != LOCKDOWN_PAIR_OK)
        return rc == LOCKDOWN_PAIR_ARG ? LOCKDOWN_PAIRING_PROTO : LOCKDOWN_PAIRING_CRYPTO;
    memcpy(lp->host_id, rec.host_id, sizeof lp->host_id);

    /* 3. Pair request. */
    plen = build_pair_request(lp, &rec, payload, sizeof payload);
    if (plen < 0) {
        lockdown_pair_record_clear(&rec);
        return LOCKDOWN_PAIRING_PROTO;
    }
    rc = send_frame(lp->inner, (const uint8_t *)payload, (size_t)plen);
    if (rc != LOCKDOWN_PAIRING_OK) {
        lockdown_pair_record_clear(&rec);
        return rc;
    }
    rc = recv_frame(lp->inner, rep, sizeof rep, &rn);
    if (rc != LOCKDOWN_PAIRING_OK) {
        lockdown_pair_record_clear(&rec);
        return rc;
    }
    if (reply_has_error(rep, rn)) {
        lockdown_pair_record_clear(&rec);
        return LOCKDOWN_PAIRING_DENIED;
    }

    /* 4. EscrowBag is optional: a device may pair without returning one. */
    {
        size_t elen = 0;
        if (reply_data(rep, rn, "EscrowBag", lp->escrow_bag, sizeof lp->escrow_bag,
                       &elen) == LOCKDOWN_PAIRING_OK)
            lp->escrow_len = elen;
    }

    /* 5. Persist. */
    if (lp->store && lp->store->save) {
        if (lp->store->save(lp->store->context, &rec, lp->system_buid,
                            lp->escrow_len ? lp->escrow_bag : NULL,
                            lp->escrow_len) != 0) {
            lockdown_pair_record_clear(&rec);
            return LOCKDOWN_PAIRING_IO;
        }
    }

    lockdown_pair_record_clear(&rec);
    return LOCKDOWN_PAIRING_OK;
}

/* ---- transport seam ---------------------------------------------------- */

static int pr_read(void *ctx, uint8_t *b, size_t n)
{ lockdown_pairing *lp = ctx; return lp->inner->read(lp->inner->ctx, b, n); }

static int pr_write(void *ctx, const uint8_t *b, size_t n)
{ lockdown_pairing *lp = ctx; return lp->inner->write(lp->inner->ctx, b, n); }

static int pr_tls(void *ctx)
{
    lockdown_pairing *lp = ctx;
    return lp->inner->start_tls ? lp->inner->start_tls(lp->inner->ctx) : -1;
}

static int pr_pair(void *ctx)
{ return lockdown_pairing_run((lockdown_pairing *)ctx) == LOCKDOWN_PAIRING_OK ? 0 : -1; }

void lockdown_pairing_bind(lockdown_pairing *lp, lockdown_transport *t)
{
    t->ctx = lp;
    t->read = pr_read;
    t->write = pr_write;
    t->start_tls = pr_tls;
    t->pair = pr_pair;
}
