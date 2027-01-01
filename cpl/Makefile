# SPDX-License-Identifier: GPL-3.0-only
#
# Cross-compile the portable cpl CarPlay protocol stack into a static library,
# libcpl.a, for the Audi MMI 3G+ (HN+R, QNX 6.3.2, SH7785, little-endian — our
# extracted P0614_2 binaries are ELF 32-bit LSB Renesas SH).
#
# This archives ONLY the host-tested, hardware-independent protocol/crypto code.
# The five on-car bring-up pieces (USB host + role switch, TLS seam, MFi identity
# glue, DM642 video, session driver / receiver main) are NOT in this repository:
# the integrator adds them and links them against libcpl.a. See
# docs/oncar-bringup.md for what each one is.
#
# The test_*.c files are never built here; the host self-tests have their own
# runner (sh cpl/test.sh).
#
# ---------------------------------------------------------------------------
# Host sanity build (default: your cc + an OpenSSL 3 for the two crypto modules):
#     make -C cpl
#     make -C cpl OPENSSL_DIR=/opt/homebrew/opt/openssl@3   # if not already there
#
# QNX cross build for the unit (Momentics 6.3.2 SDK; SH, little-endian):
#     make -C cpl \
#         CC='qcc -Vgcc_ntoshle' AR='ntoshle-ar' \
#         CRYPTO_CFLAGS='-I$(QNX_TARGET)/usr/include'
#   (Match '-Vgcc_ntoshle' / 'ntoshle-ar' to your SDK's little-endian SH target;
#    oncar-bringup.md §3 has the detail. lockdown_pair_record.c and mfi_local.c
#    need an OpenSSL-compatible libcrypto on the unit — point CRYPTO_CFLAGS at its
#    headers. If the unit has no such library, those two modules are the ones to
#    re-seat on the MMI crypto; everything else is self-contained.)
#
# Then link your binary with the library and the bring-up objects, e.g.:
#     $(CC) your_usb_qnx.o your_tls.o your_screen.o your_session.o receiver.o \
#         cpl/libcpl.a -lcrypto -ldl -o mmi-carplay-receiver
#   (-ldl: airplay_pairing.c dlopen's the crypto library at runtime for SRP BN_*.
#    -lcrypto: the two crypto modules above, plus your TLS glue.)
# ---------------------------------------------------------------------------

CC      ?= cc
AR      ?= ar
CFLAGS  ?= -O2 -std=gnu99 -Wall -Wextra
OPENSSL_DIR   ?= /opt/homebrew/opt/openssl@3
CRYPTO_CFLAGS ?= -I$(OPENSSL_DIR)/include
EXTRA_CFLAGS  ?=

LIB := libcpl.a

# Portable protocol/crypto: compiles with only the toolchain and Monocypher.
# (airplay_pairing.c is here too: it dlopen's libcrypto at run time, so it needs
#  no OpenSSL headers to compile, only -ldl at the final link.)
CORE_SRCS := \
    airplay_control_cipher.c airplay_der.c airplay_pairing.c airplay_rtsp.c \
    airplay_audio.c airplay_session.c airplay_video.c airplay_video_glue.c \
    app.c bplist.c \
    iap2_accessory.c iap2_auth.c iap2_client.c iap2_link.c iap2_link_packet.c \
    iap2_messages.c iap2_wire.c \
    lockdown_client.c lockdown_frame.c lockdown_mux.c lockdown_pairing.c \
    lockdown_plist.c \
    ncm.c sps_gate.c usbmux_conn.c usbmux_frame.c \
    vendor/monocypher/monocypher.c vendor/monocypher/monocypher-ed25519.c

# Need an OpenSSL-compatible libcrypto at compile time (and at link).
CRYPTO_SRCS := lockdown_pair_record.c mfi_local.c

OBJS := $(CORE_SRCS:.c=.o) $(CRYPTO_SRCS:.c=.o)

.PHONY: all clean
all: $(LIB)

$(LIB): $(OBJS)
	$(AR) rcs $@ $(OBJS)

# The two crypto modules take the crypto headers; lockdown_pair_record uses the
# classic RSA/X509 APIs, deprecated in OpenSSL 3 but correct here, so quiet that.
$(CRYPTO_SRCS:.c=.o): CFLAGS += $(CRYPTO_CFLAGS) -Wno-deprecated-declarations

%.o: %.c
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(LIB)
