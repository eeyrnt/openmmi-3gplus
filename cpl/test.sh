#!/bin/sh
# Build and run every cpl host test. Finishes in a few seconds.
#
#   - iap2_auth: pure, no dependencies.
#   - mfi_local: needs OpenSSL for the host build. Point at it with OPENSSL_DIR
#     if it is not at the Homebrew default. The signer is the same as BMW's
#     mbed TLS one; only the host build links OpenSSL (see mfi_local.h).
#
# The mfi test uses a THROWAWAY P-256 identity generated below, never a real
# Apple identity. The temp files live in a scratch dir and are removed.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
CC=${CC:-cc}
CFLAGS="-O2 -std=gnu99 -Wall -Wextra"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

# 1. iap2_auth
"$CC" $CFLAGS "$HERE/iap2_wire.c" "$HERE/iap2_auth.c" "$HERE/test_iap2_auth.c" -o "$OUT/t_auth"

# 1b. iap2 link packet
"$CC" $CFLAGS "$HERE/iap2_wire.c" "$HERE/iap2_auth.c" "$HERE/iap2_link_packet.c" "$HERE/test_iap2_link_packet.c" -o "$OUT/t_link"

# 1c. iap2 link engine
"$CC" $CFLAGS "$HERE/iap2_wire.c" "$HERE/iap2_auth.c" "$HERE/iap2_link_packet.c" "$HERE/iap2_link.c" "$HERE/test_iap2_link.c" -o "$OUT/t_engine"

# 1e. full stack end to end: accessory vs scripted phone
"$CC" $CFLAGS "$HERE/iap2_wire.c" "$HERE/iap2_auth.c" "$HERE/iap2_messages.c" "$HERE/iap2_client.c" "$HERE/iap2_link_packet.c" "$HERE/iap2_link.c" "$HERE/iap2_accessory.c" "$HERE/test_iap2_accessory.c" -o "$OUT/t_full"
"$OUT/t_full"

# 1d. iap2 control-session client
"$CC" $CFLAGS "$HERE/iap2_wire.c" "$HERE/iap2_auth.c" "$HERE/iap2_messages.c" "$HERE/iap2_client.c" "$HERE/test_iap2_client.c" -o "$OUT/t_client"
"$OUT/t_client"
"$OUT/t_engine"
"$OUT/t_link"
"$OUT/t_auth"

# 1g. ncm codec (pure, no deps)
"$CC" $CFLAGS "$HERE/ncm.c" "$HERE/test_ncm.c" -o "$OUT/t_ncm"
"$OUT/t_ncm"

# 1h. usbmux framing codec (pure, no deps)
"$CC" $CFLAGS "$HERE/usbmux_frame.c" "$HERE/test_usbmux_frame.c" -o "$OUT/t_usbmux"
"$OUT/t_usbmux"

# 1i. lockdown framing codec (pure, no deps)
"$CC" $CFLAGS "$HERE/lockdown_frame.c" "$HERE/test_lockdown_frame.c" -o "$OUT/t_lockdown"
"$OUT/t_lockdown"

# 1j. lockdown plist content (pure, no deps)
"$CC" $CFLAGS "$HERE/lockdown_plist.c" "$HERE/test_lockdown_plist.c" -o "$OUT/t_ld_plist"
"$OUT/t_ld_plist"

# 1k. lockdown client state machine (pure, no deps)
"$CC" $CFLAGS "$HERE/lockdown_client.c" "$HERE/lockdown_frame.c" "$HERE/lockdown_plist.c" "$HERE/test_lockdown_client.c" -o "$OUT/t_ld_client"
"$OUT/t_ld_client"

# 1l. usbmux connection manager (pure state machine, no deps)
"$CC" $CFLAGS "$HERE/usbmux_conn.c" "$HERE/test_usbmux_conn.c" -o "$OUT/t_usbmux_conn"
"$OUT/t_usbmux_conn"

# 1m. lockdown over mux adapter (pure, no deps)
"$CC" $CFLAGS "$HERE/usbmux_conn.c" "$HERE/lockdown_mux.c" "$HERE/test_lockdown_mux.c" -o "$OUT/t_ld_mux"
"$OUT/t_ld_mux"

# 1n. binary-plist reader (pure, no deps)
"$CC" $CFLAGS "$HERE/bplist.c" "$HERE/test_bplist.c" -o "$OUT/t_bplist"
"$OUT/t_bplist"

# 2. mfi_local (OpenSSL)
OSSL=${OPENSSL_DIR:-/opt/homebrew/opt/openssl@3}
if [ ! -f "$OSSL/include/openssl/evp.h" ]; then
    echo "mfi_local: OpenSSL headers not found under $OSSL" >&2
    echo "set OPENSSL_DIR to an OpenSSL 3 install (brew install openssl@3)" >&2
    exit 1
fi

# A matching identity, and a mismatched one (key from a second keypair).
gen() {   # gen <dir>: a fresh identity.pk8 + self-signed certificate.p7b
    mkdir -p "$1"
    openssl ecparam -name prime256v1 -genkey -noout -out "$1/key.pem" 2>/dev/null
    openssl pkcs8 -topk8 -nocrypt -in "$1/key.pem" -outform DER -out "$1/identity.pk8" 2>/dev/null
    openssl req -new -x509 -key "$1/key.pem" -subj /CN=throwaway -days 1 \
        -outform DER -out "$1/certificate.p7b" 2>/dev/null
}
gen "$OUT/good"
gen "$OUT/other"
# Mismatch: good key, other's certificate.
mkdir -p "$OUT/bad"
cp "$OUT/good/identity.pk8" "$OUT/bad/identity.pk8"
cp "$OUT/other/certificate.p7b" "$OUT/bad/certificate.p7b"

"$CC" $CFLAGS -I"$OSSL/include" "$HERE/mfi_local.c" "$HERE/test_mfi_local.c" \
    -L"$OSSL/lib" -lcrypto -o "$OUT/t_mfi"
"$OUT/t_mfi" "$OUT/good" "$OUT/bad"

# 3. lockdown pair record (OpenSSL). Classic RSA/X509 APIs match the on-car
#    construction; silence OpenSSL 3 deprecation warnings for this module.
"$CC" $CFLAGS -Wno-deprecated-declarations -I"$OSSL/include" \
    "$HERE/lockdown_pair_record.c" "$HERE/test_lockdown_pair_record.c" \
    -L"$OSSL/lib" -lcrypto -o "$OUT/t_ld_pair"
"$OUT/t_ld_pair"

# 4. lockdown pairing protocol (GetValue -> Pair -> EscrowBag) over a mock phone.
#    Links the pair-record crypto, so OpenSSL and the same deprecation flag.
"$CC" $CFLAGS -Wno-deprecated-declarations -I"$OSSL/include" \
    "$HERE/lockdown_pairing.c" "$HERE/lockdown_frame.c" "$HERE/bplist.c" \
    "$HERE/lockdown_pair_record.c" "$HERE/test_lockdown_pairing.c" \
    -L"$OSSL/lib" -lcrypto -o "$OUT/t_ld_pairing"
"$OUT/t_ld_pairing"

# 5. AirPlay pairing (SRP6a pair-setup + Curve25519/Ed25519 pair-verify). The
#    module uses vendored Monocypher for the modern primitives and dlopen's
#    libcrypto for the SRP BN_* (the MMI crypto lib on the car); the test links
#    OpenSSL for its own client-side bignum. Pass the libcrypto path to load.
LIBCRYPTO="$OSSL/lib/libcrypto.dylib"
[ -f "$LIBCRYPTO" ] || LIBCRYPTO="$OSSL/lib/libcrypto.so"
"$CC" $CFLAGS -I"$OSSL/include" \
    "$HERE/airplay_pairing.c" \
    "$HERE/vendor/monocypher/monocypher.c" "$HERE/vendor/monocypher/monocypher-ed25519.c" \
    "$HERE/test_airplay_pairing.c" \
    -L"$OSSL/lib" -lcrypto -o "$OUT/t_airplay_pairing"
"$OUT/t_airplay_pairing" "$LIBCRYPTO"

# 6. AirPlay control-channel cipher (length-prefixed ChaCha20-Poly1305). Monocypher
#    only; no OpenSSL. Consumes the Control keys that airplay_pairing produces.
"$CC" $CFLAGS \
    "$HERE/airplay_control_cipher.c" "$HERE/vendor/monocypher/monocypher.c" \
    "$HERE/test_airplay_control_cipher.c" -o "$OUT/t_airplay_cipher"
"$OUT/t_airplay_cipher"

# 7. AirPlay RTSP request framer (self-contained, no deps).
"$CC" $CFLAGS "$HERE/airplay_rtsp.c" "$HERE/test_airplay_rtsp.c" -o "$OUT/t_airplay_rtsp"
"$OUT/t_airplay_rtsp"

# 8. Bounded DER helpers (P7B leaf + ECDSA->raw), no OpenSSL in the module.
#    Generate a throwaway P-256 cert and wrap it in a P7B with OpenSSL for the
#    parser fixture; the ECDSA tests are self-contained.
"$CC" $CFLAGS "$HERE/airplay_der.c" "$HERE/test_airplay_der.c" -o "$OUT/t_airplay_der"
OSSL_BIN="$OSSL/bin/openssl"
[ -x "$OSSL_BIN" ] || OSSL_BIN=openssl
"$OSSL_BIN" req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes \
    -keyout "$OUT/der_key.pem" -out "$OUT/der_cert.pem" -days 1 -subj /CN=cpl-der-test >/dev/null 2>&1
"$OSSL_BIN" x509 -in "$OUT/der_cert.pem" -outform DER -out "$OUT/der_cert.der" 2>/dev/null
"$OSSL_BIN" crl2pkcs7 -nocrl -certfile "$OUT/der_cert.pem" -outform DER -out "$OUT/der_certs.p7b" 2>/dev/null
"$OUT/t_airplay_der" "$OUT/der_certs.p7b" "$OUT/der_cert.der"

# 9. CarPlay lifecycle policy (pure state machine, mock backend, no deps).
"$CC" $CFLAGS "$HERE/app.c" "$HERE/test_app.c" -o "$OUT/t_app"
"$OUT/t_app"

# 10. SPS profile-gate swap shim (pure, no deps).
"$CC" $CFLAGS "$HERE/sps_gate.c" "$HERE/test_sps_gate.c" -o "$OUT/t_sps_gate"
"$OUT/t_sps_gate"

# 11. CarPlay screen-stream video pipeline (pure; links sps_gate for SPS dims).
"$CC" $CFLAGS "$HERE/airplay_video.c" "$HERE/sps_gate.c" "$HERE/test_airplay_video.c" -o "$OUT/t_airplay_video"
"$OUT/t_airplay_video"

# 12. Video glue: screen-frame decrypt adapter + first-frame lifecycle bridge
#     (Monocypher for the AEAD; links app.c for cp_app_first_frame).
"$CC" $CFLAGS "$HERE/airplay_video_glue.c" "$HERE/app.c" \
    "$HERE/vendor/monocypher/monocypher.c" "$HERE/test_airplay_video_glue.c" \
    -o "$OUT/t_av_glue"
"$OUT/t_av_glue"

# 13. CarPlay audio RTP receiver (pure; reorder window, no deps).
"$CC" $CFLAGS "$HERE/airplay_audio.c" "$HERE/test_airplay_audio.c" -o "$OUT/t_airplay_audio"
"$OUT/t_airplay_audio"

# 14. Session coordinator: wires video + audio + mic + lifecycle per SETUP
#     (links all media modules, app.c, and Monocypher for the screen cipher).
"$CC" $CFLAGS "$HERE/airplay_session.c" "$HERE/airplay_video.c" "$HERE/airplay_audio.c" \
    "$HERE/airplay_video_glue.c" "$HERE/sps_gate.c" "$HERE/app.c" \
    "$HERE/vendor/monocypher/monocypher.c" "$HERE/test_airplay_session.c" \
    -o "$OUT/t_session"
"$OUT/t_session"

# 15. FFmpeg decoder backend: H.264 High + AAC through the cp_video/audio sinks.
#      Host/dev decoder only (the car path is the DM642 port); optional -- needs
#      libavcodec + the ffmpeg CLI. SKIP if either is absent, don't fail the suite.
if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists libavcodec libavutil 2>/dev/null; then
    "$CC" $CFLAGS $(pkg-config --cflags libavcodec libavutil) \
        "$HERE/decode_ffmpeg.c" "$HERE/test_decode_ffmpeg.c" \
        $(pkg-config --libs libavcodec libavutil) -lm -o "$OUT/t_decode_ffmpeg"
    "$OUT/t_decode_ffmpeg"
else
    echo "decode_ffmpeg: SKIP (libavcodec not found via pkg-config)"
fi

# 16. FFmpeg decoder wired into the session: real H.264 High + AAC driven END TO
#      END through cp_session's feed API (video as encrypted stream-110 screen
#      messages, audio as AAC/RTP) into the libavcodec sinks. Host/dev only; same
#      libavcodec + ffmpeg CLI gate as step 15. SKIP if either is absent.
if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists libavcodec libavutil 2>/dev/null; then
    "$CC" $CFLAGS $(pkg-config --cflags libavcodec libavutil) \
        "$HERE/airplay_session.c" "$HERE/airplay_video.c" "$HERE/airplay_audio.c" \
        "$HERE/airplay_video_glue.c" "$HERE/sps_gate.c" "$HERE/app.c" \
        "$HERE/vendor/monocypher/monocypher.c" \
        "$HERE/decode_ffmpeg.c" "$HERE/test_ffmpeg_session.c" \
        $(pkg-config --libs libavcodec libavutil) -lm -o "$OUT/t_ffmpeg_session"
    "$OUT/t_ffmpeg_session"
else
    echo "ffmpeg_session: SKIP (libavcodec not found via pkg-config)"
fi

echo "all cpl tests passed"
