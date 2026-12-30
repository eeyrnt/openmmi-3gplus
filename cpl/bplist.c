/* SPDX-License-Identifier: GPL-3.0-only
 * See bplist.h. Minimal bplist00 reader: one top-level dict, value by ASCII key.
 * Input is untrusted device data, so every offset and length is range-checked
 * against the buffer before it is dereferenced.
 */
#include "bplist.h"
#include <string.h>

static uint64_t rd_be(const uint8_t *p, int n)
{ uint64_t v = 0; int i; for (i = 0; i < n; i++) v = (v << 8) | p[i]; return v; }

/* Decode an object's count/length nibble at `off` (object region is [8, tab)).
 * Sets *count (element or byte count) and *body (first content byte). */
static int obj_count(const uint8_t *buf, size_t tab, size_t off,
                     uint64_t *count, size_t *body)
{
    uint8_t lo, im;
    int isz;
    if (off >= tab) return BPLIST_TRUNC;
    lo = buf[off] & 0x0F;
    if (lo != 0x0F) { *count = lo; *body = off + 1; return BPLIST_OK; }
    if (off + 1 >= tab) return BPLIST_TRUNC;
    im = buf[off + 1];
    if ((im & 0xF0) != 0x10) return BPLIST_BADFMT;      /* count is an int */
    isz = 1 << (im & 0x0F);
    if (isz < 1 || isz > 8 || off + 2 + (size_t)isz > tab) return BPLIST_TRUNC;
    *count = rd_be(buf + off + 2, isz);
    *body = off + 2 + (size_t)isz;
    return BPLIST_OK;
}

int bplist_is_binary(const uint8_t *buf, size_t len)
{ return buf && len >= 8 && memcmp(buf, "bplist00", 8) == 0; }

int bplist_dict_get(const uint8_t *buf, size_t len, const char *key,
                    int *type, const uint8_t **val, size_t *vlen, int *bool_val)
{
    const uint8_t *tr;
    int offSize, refSize, rc;
    uint64_t numObj, topRef, offTab64, cnt, i;
    size_t tab, dictoff, body, keyrefs, valrefs, klen;

    if (!buf || !key) return BPLIST_BADFMT;
    if (len < 8 + 32 || memcmp(buf, "bplist00", 8) != 0) return BPLIST_BADFMT;
    klen = strlen(key);
    tr = buf + len - 32;
    offSize = tr[6];
    refSize = tr[7];
    if (offSize < 1 || offSize > 8 || refSize < 1 || refSize > 8) return BPLIST_BADFMT;
    numObj = rd_be(tr + 8, 8);
    topRef = rd_be(tr + 16, 8);
    offTab64 = rd_be(tr + 24, 8);
    tab = len - 32;
    if (numObj == 0 || topRef >= numObj) return BPLIST_BADFMT;
    if (offTab64 < 8 || offTab64 > tab) return BPLIST_TRUNC;
    if (numObj > (uint64_t)tab / (uint64_t)offSize) return BPLIST_TRUNC;
    if ((size_t)offTab64 + (size_t)(numObj * offSize) > tab) return BPLIST_TRUNC;

#define GETOFF(idx) ((size_t)rd_be(buf + (size_t)offTab64 + (size_t)(idx) * offSize, offSize))

    dictoff = GETOFF(topRef);
    if (dictoff >= (size_t)offTab64) return BPLIST_TRUNC;
    if ((buf[dictoff] & 0xF0) != 0xD0) return BPLIST_BADFMT;   /* top object is a dict */
    rc = obj_count(buf, (size_t)offTab64, dictoff, &cnt, &body);
    if (rc != BPLIST_OK) return rc;
    if (cnt > (uint64_t)tab) return BPLIST_TRUNC;              /* overflow guard */
    if (body + (size_t)(2 * cnt * refSize) > (size_t)offTab64) return BPLIST_TRUNC;
    keyrefs = body;
    valrefs = body + (size_t)(cnt * refSize);

    for (i = 0; i < cnt; i++) {
        uint64_t kidx = rd_be(buf + keyrefs + (size_t)(i * refSize), refSize);
        uint64_t kc;
        size_t koff, kb;
        if (kidx >= numObj) return BPLIST_TRUNC;
        koff = GETOFF(kidx);
        if (koff >= (size_t)offTab64) return BPLIST_TRUNC;
        if ((buf[koff] & 0xF0) != 0x50) continue;             /* ASCII-string keys only */
        rc = obj_count(buf, (size_t)offTab64, koff, &kc, &kb);
        if (rc != BPLIST_OK) return rc;
        if (kb + (size_t)kc > (size_t)offTab64) return BPLIST_TRUNC;
        if (kc == klen && memcmp(buf + kb, key, klen) == 0) {
            uint64_t vidx = rd_be(buf + valrefs + (size_t)(i * refSize), refSize);
            size_t voff;
            uint8_t hi;
            if (vidx >= numObj) return BPLIST_TRUNC;
            voff = GETOFF(vidx);
            if (voff >= (size_t)offTab64) return BPLIST_TRUNC;
            hi = buf[voff] & 0xF0;
            if (hi == 0x40 || hi == 0x50) {                   /* data or ASCII string */
                uint64_t vc;
                size_t vb;
                rc = obj_count(buf, (size_t)offTab64, voff, &vc, &vb);
                if (rc != BPLIST_OK) return rc;
                if (vb + (size_t)vc > (size_t)offTab64) return BPLIST_TRUNC;
                if (type) *type = hi == 0x40 ? BPLIST_DATA : BPLIST_STRING;
                if (val) *val = buf + vb;
                if (vlen) *vlen = (size_t)vc;
                return BPLIST_OK;
            }
            if (buf[voff] == 0x08 || buf[voff] == 0x09) {     /* bool */
                if (type) *type = BPLIST_BOOL;
                if (bool_val) *bool_val = buf[voff] == 0x09;
                if (val) *val = NULL;
                if (vlen) *vlen = 0;
                return BPLIST_OK;
            }
            return BPLIST_BADFMT;                             /* unsupported value type */
        }
    }
    return BPLIST_NOTFOUND;
#undef GETOFF
}
