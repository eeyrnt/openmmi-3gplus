/* iAP2 MFi authentication frames. See iap2_auth.h. Follows bmw-cic-mmi. */
#include "iap2_auth.h"

#include <stdlib.h>

uint8_t *cpl_auth_certificate_frame(const struct cpl_mfi *mfi, size_t *frame_len)
{
	struct iap2_buf body;
	uint8_t *frame;
	if (!mfi || !mfi->certificate || mfi->certificate_len == 0)
		return NULL;
	iap2_buf_init(&body);
	iap2_put_bytes(&body, 0, mfi->certificate, mfi->certificate_len);
	frame = body.failed ? NULL
	                    : iap2_frame_encode(CPL_IAP2_CERTIFICATE, body.data, body.len, frame_len);
	iap2_buf_free(&body);
	return frame;
}

uint8_t *cpl_auth_challenge_response_frame(const struct cpl_mfi *mfi,
                                           const uint8_t *request_body, size_t request_len,
                                           size_t *frame_len)
{
	struct iap2_param challenge;
	uint8_t sig[CPL_MFI_SIGNATURE_BYTES];
	size_t sig_len = sizeof sig;
	struct iap2_buf body;
	uint8_t *frame;

	if (!mfi || !mfi->sign)
		return NULL;
	if (iap2_param_find(request_body, request_len, 0, &challenge) != 1)
		return NULL;
	if (challenge.len != CPL_MFI_DIGEST_BYTES)   /* v3 signer expects a 32-byte digest */
		return NULL;
	if (mfi->sign(mfi->ctx, challenge.data, challenge.len, sig, &sig_len) != 0)
		return NULL;
	if (sig_len != CPL_MFI_SIGNATURE_BYTES)
		return NULL;

	iap2_buf_init(&body);
	iap2_put_bytes(&body, 0, sig, sig_len);
	frame = body.failed ? NULL
	                    : iap2_frame_encode(CPL_IAP2_CHALLENGE_RESPONSE, body.data, body.len, frame_len);
	iap2_buf_free(&body);
	return frame;
}
