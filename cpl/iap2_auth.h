#ifndef CPL_IAP2_AUTH_H
#define CPL_IAP2_AUTH_H
/*
 * iAP2 MFi authentication, the message layer that carries the accessory
 * identity to the iPhone. Follows wdijahah/bmw-cic-mmi (GPL-3.0): the whole
 * certificate and the signature each travel as parameter id 0 of a CSM frame
 * (see iap2_wire.h); the iAP2 link below fragments a large frame across link
 * packets, so there is no application-level sectioning.
 *
 * The exchange (message ids, group 0xAA):
 *   iPhone  0xAA00 request-certificate
 *   us      0xAA01 certificate               param 0 = certificate bytes
 *   iPhone  0xAA02 request-challenge-response param 0 = 32-byte challenge
 *   us      0xAA03 challenge-response         param 0 = 64-byte signature
 *   iPhone  0xAA05 authentication-succeeded   (or 0xAA04 failed)
 */
#include "iap2_wire.h"
#include "mfi.h"

enum {
	CPL_IAP2_REQUEST_CERTIFICATE       = 0xAA00,
	CPL_IAP2_CERTIFICATE               = 0xAA01,
	CPL_IAP2_REQUEST_CHALLENGE_RESPONSE = 0xAA02,
	CPL_IAP2_CHALLENGE_RESPONSE        = 0xAA03,
	CPL_IAP2_AUTHENTICATION_FAILED     = 0xAA04,
	CPL_IAP2_AUTHENTICATION_SUCCEEDED  = 0xAA05
};

#define CPL_MFI_DIGEST_BYTES    32   /* v3 challenge is a SHA-256-sized digest */
#define CPL_MFI_SIGNATURE_BYTES 64   /* P-256 ECDSA r || s */

/* Build the 0xAA01 certificate frame from the signer's certificate. Returns a
 * malloc'd frame (free it) and sets *frame_len; NULL on failure. */
uint8_t *cpl_auth_certificate_frame(const struct cpl_mfi *mfi, size_t *frame_len);

/* Given the body of a received 0xAA02, read the 32-byte challenge (parameter
 * 0), sign it with the signer, and build the 0xAA03 response frame. Returns a
 * malloc'd frame (free it) and sets *frame_len; NULL if the challenge is
 * missing or the wrong size, or the signer fails. */
uint8_t *cpl_auth_challenge_response_frame(const struct cpl_mfi *mfi,
                                           const uint8_t *request_body, size_t request_len,
                                           size_t *frame_len);

#endif /* CPL_IAP2_AUTH_H */
