/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/lockdown_pair_record -- generates the RSA/X.509 pair record the iPhone's
 * lockdown service needs to Trust this host, from the device's RSA public key
 * (lockdown GetValue "DevicePublicKey"). Faithful port of the DiPlay-lineage
 * r8_pair.h r8_generate() (johnsonliu51/lkusinski, GPL-3.0): the on-car code
 * dlopen's the MMI crypto library and binds these OpenSSL symbols at runtime;
 * host-side we link OpenSSL directly, the same way cpl/mfi_local.c does.
 *
 * It produces fresh credentials for THIS session only: a self-signed root, a
 * host leaf, and a device leaf carrying the iPhone's own public key, plus the
 * root and host private keys. No Apple desktop pairing material, no phone
 * private key, nothing persistent is imported. The caller wraps these PEM
 * blobs (base64 <data>) into the lockdown Pair request; see cpl/lockdown_pairing.
 */
#ifndef CPL_LOCKDOWN_PAIR_RECORD_H
#define CPL_LOCKDOWN_PAIR_RECORD_H

#include <stddef.h>

#define LOCKDOWN_PEM_CAP 4096u

enum {
    LOCKDOWN_PAIR_OK = 0,
    LOCKDOWN_PAIR_ARG = -1,
    LOCKDOWN_PAIR_CRYPTO = -2,   /* a key/cert operation failed */
    LOCKDOWN_PAIR_CAP = -3       /* a PEM blob did not fit LOCKDOWN_PEM_CAP */
};

typedef struct {
    char host_id[37];                        /* UUID, 36 chars + NUL */
    char root_cert[LOCKDOWN_PEM_CAP];        size_t root_cert_len;
    char host_cert[LOCKDOWN_PEM_CAP];        size_t host_cert_len;
    char device_cert[LOCKDOWN_PEM_CAP];      size_t device_cert_len;
    char root_key[LOCKDOWN_PEM_CAP];         size_t root_key_len;   /* secret */
    char host_key[LOCKDOWN_PEM_CAP];         size_t host_key_len;   /* secret */
} lockdown_pair_record;

/* device_pubkey_pem: the iPhone's DevicePublicKey, PKCS#1 "RSA PUBLIC KEY" PEM
 * (2048..8192 bits). system_buid: a 36-char UUID string. On success fills *out
 * and returns LOCKDOWN_PAIR_OK; otherwise a negative LOCKDOWN_PAIR_* and *out is
 * left wiped. The caller must clear *out when done (it holds private keys). */
int lockdown_pair_record_generate(const char *device_pubkey_pem, size_t pem_len,
                                  const char *system_buid, lockdown_pair_record *out);

/* Volatile-wipe the record, private keys included. */
void lockdown_pair_record_clear(lockdown_pair_record *r);

#endif
