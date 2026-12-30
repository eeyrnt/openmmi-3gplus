#ifndef CPL_MFI_LOCAL_H
#define CPL_MFI_LOCAL_H
/*
 * File-backed MFi signer: the "add the key to a file, then install" path.
 *
 * Loads an accessory identity from a directory the car owner fills in at install
 * time — never from this repository:
 *   certificate.p7b   the accessory certificate, sent to the iPhone as-is
 *   identity.pk8      the matching P-256 private key, unencrypted PKCS#8 DER
 * The private key never leaves the process; only the certificate and the
 * signatures it produces go on the wire.
 *
 * Follows wdijahah/bmw-cic-mmi cpl/src/mfi/mfi_local.c (GPL-3.0): MFi protocol
 * major 3, raw ECDSA over a 32-byte digest, signature written as r || s. That
 * project signs with mbed TLS; this one signs with the host's OpenSSL so it
 * builds and is tested on a PC. The on-car build will use mbed TLS, as BMW's
 * does; the interface and file formats are identical either way.
 *
 * The identity must be one the owner is authorized to use. This project does
 * not supply, request, extract, or help extract an Apple identity.
 */
#include "mfi.h"

/* Load certificate.p7b and identity.pk8 from `directory`, check that the key
 * matches the certificate, and return a signer. NULL on any failure (missing
 * file, wrong format, key/cert mismatch). Free it with cpl_mfi_local_free. */
struct cpl_mfi *cpl_mfi_local_load(const char *directory);

void cpl_mfi_local_free(struct cpl_mfi *mfi);

#endif /* CPL_MFI_LOCAL_H */
