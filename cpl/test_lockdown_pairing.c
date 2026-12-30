/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for cpl/lockdown_pairing against a mock iPhone. The mock
 * generates a throwaway RSA-2048 device key, answers GetValue with its PKCS#1
 * public key, and answers Pair with an EscrowBag -- replies framed and sent as
 * XML plist (exercising the XML reply path; the binary path is covered by
 * test_bplist). We check the exchange drives to OK, fills host_id and the escrow
 * bag, hands a usable record to the store, and that the Pair request we emitted
 * actually carried the certificates.
 */
#include "lockdown_pairing.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <openssl/rsa.h>
#include <openssl/bn.h>
#include <openssl/pem.h>
#include <openssl/evp.h>

/* ---- mock iPhone ------------------------------------------------------- */

static char g_pubkey_pem[2048];           /* device PKCS#1 public key PEM */
static const unsigned char ESCROW[] = { 0x11, 0x22, 0x33, 0x44, 0x55 };

static uint8_t g_pending[8192];           /* framed reply waiting to be read */
static size_t g_pending_len, g_pending_off;
static int g_step;
static char g_pair_request[32768];        /* the Pair request body we captured */
static size_t g_pair_request_len;

static size_t b64(const unsigned char *in, int n, char *out)
{ return (size_t)EVP_EncodeBlock((unsigned char *)out, in, n); }

static void frame_xml(const char *xml)
{
    size_t n = strlen(xml);
    assert(4 + n <= sizeof g_pending);
    g_pending[0] = (uint8_t)(n >> 24); g_pending[1] = (uint8_t)(n >> 16);
    g_pending[2] = (uint8_t)(n >> 8);  g_pending[3] = (uint8_t)n;
    memcpy(g_pending + 4, xml, n);
    g_pending_len = 4 + n;
    g_pending_off = 0;
}

static int mock_write(void *ctx, const uint8_t *buf, size_t n)
{
    char xml[8192];
    (void)ctx;
    g_step++;
    if (g_step == 1) {                    /* reply to GetValue DevicePublicKey */
        char b[2048];
        b64((const unsigned char *)g_pubkey_pem, (int)strlen(g_pubkey_pem), b);
        snprintf(xml, sizeof xml,
            "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict>"
            "<key>Key</key><string>DevicePublicKey</string>"
            "<key>Value</key><data>%s</data>"
            "<key>Request</key><string>GetValue</string></dict></plist>", b);
        frame_xml(xml);
    } else {                              /* reply to Pair */
        char b[64];
        /* capture the Pair request body (strip the 4-byte frame header) */
        assert(n > 4 && n - 4 < sizeof g_pair_request);
        memcpy(g_pair_request, buf + 4, n - 4);
        g_pair_request_len = n - 4;
        b64(ESCROW, (int)sizeof ESCROW, b);
        snprintf(xml, sizeof xml,
            "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict>"
            "<key>EscrowBag</key><data>%s</data></dict></plist>", b);
        frame_xml(xml);
    }
    return 0;                             /* all n written */
}

static int mock_read(void *ctx, uint8_t *buf, size_t cap)
{
    size_t rem = g_pending_len - g_pending_off, k;
    (void)ctx;
    if (rem == 0)
        return 0;
    k = cap < rem ? cap : rem;
    memcpy(buf, g_pending + g_pending_off, k);
    g_pending_off += k;
    return (int)k;
}

/* ---- store ------------------------------------------------------------- */

static struct {
    int called;
    char host_id[37];
    size_t device_cert_len;
    uint8_t escrow[64];
    size_t escrow_len;
} g_saved;

static int store_save(void *context, const lockdown_pair_record *rec,
                      const char *system_buid, const uint8_t *escrow, size_t elen)
{
    (void)context; (void)system_buid;
    g_saved.called = 1;
    memcpy(g_saved.host_id, rec->host_id, sizeof g_saved.host_id);
    g_saved.device_cert_len = rec->device_cert_len;
    g_saved.escrow_len = elen;
    if (escrow && elen <= sizeof g_saved.escrow)
        memcpy(g_saved.escrow, escrow, elen);
    return 0;
}

/* ---- the device key ---------------------------------------------------- */

static void make_device_pubkey(void)
{
    RSA *r = RSA_new();
    BIGNUM *e = BN_new();
    BIO *bio = BIO_new(BIO_s_mem());
    char *p;
    long len;
    BN_set_word(e, RSA_F4);
    assert(RSA_generate_key_ex(r, 2048, e, NULL) == 1);
    assert(PEM_write_bio_RSAPublicKey(bio, r) == 1);   /* PKCS#1 "RSA PUBLIC KEY" */
    len = BIO_get_mem_data(bio, &p);
    assert(len > 0 && (size_t)len < sizeof g_pubkey_pem);
    memcpy(g_pubkey_pem, p, (size_t)len);
    g_pubkey_pem[len] = '\0';
    BIO_free(bio);
    BN_free(e);
    RSA_free(r);
}

int main(void)
{
    lockdown_transport inner;
    lockdown_pairing_store store;
    lockdown_pairing lp;
    int rc;

    make_device_pubkey();

    memset(&inner, 0, sizeof inner);
    inner.read = mock_read;
    inner.write = mock_write;

    store.context = NULL;
    store.save = store_save;

    memset(&lp, 0, sizeof lp);
    lp.inner = &inner;
    lp.system_buid = "11112222-3333-4444-5555-666677778888";
    lp.store = &store;

    rc = lockdown_pairing_run(&lp);
    assert(rc == LOCKDOWN_PAIRING_OK);

    /* host_id is a 36-char UUID; escrow captured verbatim */
    assert(strlen(lp.host_id) == 36);
    assert(lp.escrow_len == sizeof ESCROW);
    assert(memcmp(lp.escrow_bag, ESCROW, sizeof ESCROW) == 0);

    /* store saw the same record and escrow */
    assert(g_saved.called == 1);
    assert(strcmp(g_saved.host_id, lp.host_id) == 0);
    assert(g_saved.device_cert_len > 0);
    assert(g_saved.escrow_len == sizeof ESCROW);
    assert(memcmp(g_saved.escrow, ESCROW, sizeof ESCROW) == 0);

    /* the Pair request we emitted carried the certificates */
    g_pair_request[g_pair_request_len] = '\0';
    assert(strstr(g_pair_request, "<string>Pair</string>") != NULL);
    assert(strstr(g_pair_request, "<key>DeviceCertificate</key>") != NULL);
    assert(strstr(g_pair_request, "<key>HostID</key>") != NULL);
    assert(strstr(g_pair_request, lp.host_id) != NULL);

    printf("cpl lockdown_pairing self-test OK\n");
    return 0;
}
