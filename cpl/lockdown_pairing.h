/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/lockdown_pairing -- drives the lockdown Pair exchange over an open
 * lockdown byte transport (usbmux TCP 62078, e.g. a bound cpl/lockdown_mux):
 *
 *   1. GetValue "DevicePublicKey"           -> the iPhone's RSA public key
 *   2. cpl/lockdown_pair_record_generate()  -> RSA/X.509 pair record from it
 *   3. Pair {PairRecord, PairingOptions}    -> the on-screen Trust prompt
 *   4. keep the EscrowBag the device returns
 *
 * This is the pair() seam cpl/lockdown_client leaves to the caller, split out so
 * the crypto (module 3a) and the protocol (here) stay separate. Requests are
 * sent as XML (lockdown accepts XML); replies are read as binary plist (what a
 * real device sends -- cpl/bplist) with an XML fallback for mocks/older devices.
 *
 * Provenance: the GetValue->generate->Pair sequence and the PairRecord field set
 * follow the DiPlay-lineage r8_pair.h r9_pair_new() (johnsonliu51/lkusinski,
 * GPL-3.0-only) and classic libimobiledevice. Host-tested in test_lockdown_pairing.c.
 */
#ifndef CPL_LOCKDOWN_PAIRING_H
#define CPL_LOCKDOWN_PAIRING_H

#include <stddef.h>
#include <stdint.h>

#include "lockdown_client.h"       /* lockdown_transport */
#include "lockdown_pair_record.h"  /* lockdown_pair_record */

enum {
    LOCKDOWN_PAIRING_OK = 0,
    LOCKDOWN_PAIRING_ARG = -1,
    LOCKDOWN_PAIRING_IO = -2,      /* transport read/write failed or closed */
    LOCKDOWN_PAIRING_PROTO = -3,   /* reply too short, unparseable, or missing a field */
    LOCKDOWN_PAIRING_DENIED = -4,  /* device returned an Error (e.g. user declined Trust) */
    LOCKDOWN_PAIRING_CRYPTO = -5   /* pair-record generation failed */
};

#define LOCKDOWN_ESCROW_CAP 1024u  /* escrow bags are small; cap defensively */

/* Where a completed pairing is kept for reuse on later sessions. Optional. */
typedef struct lockdown_pairing_store {
    void *context;
    /* escrow_bag may be NULL/0 if the device sent none. Return 0 on success. */
    int (*save)(void *context, const lockdown_pair_record *rec,
                const char *system_buid,
                const uint8_t *escrow_bag, size_t escrow_len);
} lockdown_pairing_store;

typedef struct lockdown_pairing {
    lockdown_transport *inner;            /* open lockdown byte transport (ctx/read/write) */
    const char *system_buid;              /* 36-char UUID for this host */
    const lockdown_pairing_store *store;  /* NULL = don't persist */
    /* filled by a successful run: */
    char host_id[37];                     /* the pair record's HostID (use in StartSession) */
    uint8_t escrow_bag[LOCKDOWN_ESCROW_CAP];
    size_t escrow_len;
} lockdown_pairing;

/* Run the Pair exchange once over lp->inner. On OK, lp->host_id / lp->escrow_bag
 * are set and (if lp->store) the record has been handed to store->save. */
int lockdown_pairing_run(lockdown_pairing *lp);

/* Wire lp in as a lockdown_transport's pair() seam: t->ctx=lp, t->pair runs the
 * exchange, read/write/start_tls delegate to lp->inner. Zero t first. Note the
 * caller must pass lp->host_id to lockdown_session once the run has filled it. */
void lockdown_pairing_bind(lockdown_pairing *lp, lockdown_transport *t);

#endif
