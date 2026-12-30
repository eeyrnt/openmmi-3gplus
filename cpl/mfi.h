#ifndef CPL_MFI_H
#define CPL_MFI_H
/*
 * The Apple accessory identity used to prove to the iPhone that the car is an
 * approved CarPlay accessory (iAP2 authentication, and AirPlay auth-setup).
 *
 * This project NEVER ships, requests, or links an identity. The installer the
 * car owner runs supplies one at runtime from a directory on the SD card, and
 * the .gitignore keeps every certificate/key extension out of the repository.
 * A unit that has its own Apple authentication chip provides the same interface
 * instead, with `sign` driving the chip (see docs/carplay-file-map.md).
 *
 * So the code here is written against this interface only. It builds and is
 * tested without any identity; the signer is provided separately, on the car.
 */
#include <stddef.h>
#include <stdint.h>

struct cpl_mfi {
	/* The accessory certificate exactly as it goes on the wire (the file's
	 * bytes: a PKCS#7 SignedData for 2.0x chips, a single DER cert for 3.0). */
	const uint8_t *certificate;
	size_t         certificate_len;

	/* Opaque state for the signer below (a key handle, or the chip's fd). */
	void *ctx;

	/*
	 * Sign the iPhone's challenge. `digest` is the challenge bytes as the
	 * authentication protocol delivers them; the signer hashes and signs them
	 * as its protocol version requires (RSA-1024/SHA-1 for a 2.0x chip,
	 * P-256/ECDSA for 3.0). Writes the signature to `sig`, which has room for
	 * `*sig_len` bytes; on success returns 0 and sets `*sig_len` to the length
	 * written. Returns -1 on failure (and `*sig_len` is unspecified).
	 *
	 * Provided by the car: a chip-backed signer for a unit's own chip, or a
	 * file-backed signer the installer builds from the owner's identity. Both
	 * are outside this repository.
	 */
	int (*sign)(void *ctx, const uint8_t *digest, size_t digest_len,
	            uint8_t *sig, size_t *sig_len);
};

#endif /* CPL_MFI_H */
