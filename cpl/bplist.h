/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/bplist -- a tiny, bounds-checked reader for Apple binary plists
 * (bplist00). A real iPhone answers lockdown GetValue / Pair with a binary
 * plist, not XML, so the pairing step reads the one or two fields it needs
 * (DevicePublicKey, EscrowBag, Error) out of the device's reply with this.
 *
 * It reads ONE top-level dict and fetches a value by ASCII key. It is a reader
 * only (no writer -- requests are sent as XML, which lockdown also accepts), it
 * allocates nothing, and every offset/length from the (untrusted) buffer is
 * bounds-checked before use. Not a general plist library: nested containers and
 * the numeric/date/uid types are not decoded, only what pairing reads.
 */
#ifndef CPL_BPLIST_H
#define CPL_BPLIST_H

#include <stddef.h>
#include <stdint.h>

enum {
    BPLIST_OK = 0,
    BPLIST_NOTFOUND = 1,     /* well-formed, key absent */
    BPLIST_BADFMT = -1,      /* not a bplist00 / malformed / unsupported type */
    BPLIST_TRUNC = -2        /* an offset or length ran past the buffer */
};

enum { BPLIST_DATA = 0, BPLIST_STRING = 1, BPLIST_BOOL = 2 };

/* Is this buffer a binary plist? (cheap prefix check) */
int bplist_is_binary(const uint8_t *buf, size_t len);

/* Fetch top-level dict value for ASCII key. On BPLIST_OK sets *type:
 *   BPLIST_DATA / BPLIST_STRING -> *val,*vlen point INTO buf (not NUL-terminated)
 *   BPLIST_BOOL                 -> *bool_val is 0/1 (*val=NULL,*vlen=0)
 * val/vlen/bool_val may be NULL if not wanted. ASCII (0x5x) strings only;
 * a UTF-16 string value is reported BPLIST_BADFMT. */
int bplist_dict_get(const uint8_t *buf, size_t len, const char *key,
                    int *type, const uint8_t **val, size_t *vlen, int *bool_val);

#endif
