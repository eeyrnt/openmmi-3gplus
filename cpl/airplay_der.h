/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/airplay_der -- two bounded, non-recursive DER helpers, no OpenSSL, so the
 * MFi auth path can run on the car where OpenSSL is not present:
 *   cp_p7b_single_certificate -- extract the single X.509 leaf from a PKCS#7
 *     (P7B) SignedData blob (<=16 KiB), returning a pointer into the input.
 *   cp_ecdsa_der_to_raw -- convert a DER ECDSA signature (SEQUENCE{INTEGER r,
 *     INTEGER s}) to the 64-byte raw r||s form, each padded to 32 bytes and
 *     range-checked against the P-256 group order.
 * Faithful port of the DiPlay-lineage DER helpers (src/der.c); parsing untouched,
 * only this header and the include path differ. Host-tested.
 */
#ifndef CPL_AIRPLAY_DER_H
#define CPL_AIRPLAY_DER_H
#include <stddef.h>

int cp_p7b_single_certificate(const unsigned char *, size_t, const unsigned char **, size_t *);
int cp_ecdsa_der_to_raw(const unsigned char *, size_t, unsigned char out[64]);

#endif
