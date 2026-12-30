/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for cpl/airplay_control_cipher. Two ciphers with mirrored keys
 * (A.write == B.read) stand in for the two ends of the AirPlay control channel.
 * Covers: a round trip each way, a >16 KiB message that must split into counted
 * chunks, a byte-at-a-time delivery that must reassemble, and a tampered frame
 * that must fail authentication.
 */
#include "airplay_control_cipher.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* A callback context: either feed straight into the peer cipher, or collect the
 * ciphertext into a wire buffer, and collect decrypted plaintext into recv. */
struct ep {
    struct cp_control_cipher *dest;   /* non-NULL: encrypted -> dest.feed */
    unsigned char *wire; size_t *wire_len;   /* else: encrypted -> wire */
    unsigned char *recv; size_t *recv_len;   /* plaintext -> recv */
};

static int on_encrypted(void *c, const unsigned char *b, size_t n)
{
    struct ep *e = c;
    if (e->dest) return cp_control_cipher_feed(e->dest, b, n);
    memcpy(e->wire + *e->wire_len, b, n);
    *e->wire_len += n;
    return 0;
}

static int on_plain(void *c, const unsigned char *b, size_t n)
{
    struct ep *e = c;
    memcpy(e->recv + *e->recv_len, b, n);
    *e->recv_len += n;
    return 0;
}

static const unsigned char K1[32] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
                                     17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32};
static const unsigned char K2[32] = {32,31,30,29,28,27,26,25,24,23,22,21,20,19,18,17,
                                     16,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1};

static void test_roundtrip(void)
{
    static unsigned char recvA[40000], recvB[40000], big[20000];
    size_t rA = 0, rB = 0;
    struct ep ea = {0}, eb = {0};
    struct cp_control_cipher *A, *B;
    unsigned i;

    ea.recv = recvA; ea.recv_len = &rA;
    eb.recv = recvB; eb.recv_len = &rB;
    A = cp_control_cipher_create(K1, K2, on_plain, on_encrypted, &ea);   /* read K1, write K2 */
    B = cp_control_cipher_create(K2, K1, on_plain, on_encrypted, &eb);   /* read K2, write K1 */
    assert(A && B);
    ea.dest = B;   /* A's ciphertext goes into B */
    eb.dest = A;   /* and vice versa */

    assert(cp_control_cipher_send(A, (const unsigned char *)"hello carkit", 12) == 0);
    assert(rB == 12 && memcmp(recvB, "hello carkit", 12) == 0);

    assert(cp_control_cipher_send(B, (const unsigned char *)"ack", 3) == 0);
    assert(rA == 3 && memcmp(recvA, "ack", 3) == 0);

    /* a second message continues the per-direction counter */
    assert(cp_control_cipher_send(A, (const unsigned char *)"two", 3) == 0);
    assert(rB == 15 && memcmp(recvB + 12, "two", 3) == 0);

    /* >16 KiB: must split into chunks and reassemble */
    for (i = 0; i < sizeof big; i++) big[i] = (unsigned char)(i * 7 + 1);
    rB = 0;
    assert(cp_control_cipher_send(A, big, sizeof big) == 0);
    assert(rB == sizeof big && memcmp(recvB, big, sizeof big) == 0);

    cp_control_cipher_destroy(A);
    cp_control_cipher_destroy(B);
    printf("  control-cipher round trip ok\n");
}

static void test_partial_and_tamper(void)
{
    static unsigned char wire[8192], recvB[8192];
    size_t wl = 0, rB = 0;
    struct ep ea = {0}, eb = {0};
    struct cp_control_cipher *A, *B;
    const char *msg = "a message delivered one byte at a time";
    size_t i, n = strlen(msg);

    ea.wire = wire; ea.wire_len = &wl;              /* A encrypts to the wire buffer */
    eb.recv = recvB; eb.recv_len = &rB;
    A = cp_control_cipher_create(K1, K2, on_plain, on_encrypted, &ea);
    B = cp_control_cipher_create(K2, K1, on_plain, on_encrypted, &eb);
    assert(A && B);

    assert(cp_control_cipher_send(A, (const unsigned char *)msg, n) == 0);
    assert(wl == n + 18);                           /* 2 len + ciphertext + 16 tag */

    /* feed the frame to B one byte at a time -> must reassemble */
    for (i = 0; i < wl; i++)
        assert(cp_control_cipher_feed(B, wire + i, 1) == 0);
    assert(rB == n && memcmp(recvB, msg, n) == 0);

    /* tamper: flip a ciphertext byte of a fresh frame -> auth must fail */
    {
        static unsigned char wire2[256], recvC[256];
        size_t wl2 = 0, rC = 0;
        struct ep e2 = {0}, e3 = {0};
        struct cp_control_cipher *C, *D;
        e2.wire = wire2; e2.wire_len = &wl2;
        e3.recv = recvC; e3.recv_len = &rC;
        C = cp_control_cipher_create(K1, K2, on_plain, on_encrypted, &e2);
        D = cp_control_cipher_create(K2, K1, on_plain, on_encrypted, &e3);
        assert(C && D);
        assert(cp_control_cipher_send(C, (const unsigned char *)"secret", 6) == 0);
        wire2[2] ^= 0x01;                           /* corrupt first ciphertext byte */
        assert(cp_control_cipher_feed(D, wire2, wl2) == -1);
        assert(rC == 0);                            /* nothing delivered */
        cp_control_cipher_destroy(C);
        cp_control_cipher_destroy(D);
    }

    cp_control_cipher_destroy(A);
    cp_control_cipher_destroy(B);
    printf("  control-cipher partial + tamper ok\n");
}

int main(void)
{
    test_roundtrip();
    test_partial_and_tamper();
    printf("cpl airplay_control_cipher self-test OK\n");
    return 0;
}
