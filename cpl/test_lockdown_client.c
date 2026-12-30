/* Host self-test for the lockdown client state machine. A mock transport frames
 * a scripted list of reply plists and serves them; the hooks record whether
 * pair/TLS were invoked. Covers the happy TLS path, a no-SSL device, a device
 * Error, and the device demanding TLS when no start_tls hook is supplied. */
#include "lockdown_client.h"
#include "lockdown_frame.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

struct mock {
    const char **replies;
    int nreplies, idx;
    uint8_t cur[2048];
    size_t cur_len, cur_off;
    int tls_called, pair_called;
};

static int mock_read(void *ctx, uint8_t *buf, size_t cap)
{
    struct mock *m = ctx;
    if (m->cur_off >= m->cur_len) {
        if (m->idx >= m->nreplies)
            return 0; /* EOF */
        const char *r = m->replies[m->idx++];
        int t = lockdown_build((const uint8_t *)r, strlen(r), m->cur, sizeof m->cur);
        assert(t > 0);
        m->cur_len = (size_t)t;
        m->cur_off = 0;
    }
    size_t avail = m->cur_len - m->cur_off;
    size_t n = avail < cap ? avail : cap;
    memcpy(buf, m->cur + m->cur_off, n);
    m->cur_off += n;
    return (int)n;
}
static int mock_write(void *ctx, const uint8_t *buf, size_t n)
{
    (void)ctx; (void)buf; (void)n;
    return 0; /* requests are discarded; the script drives the replies */
}
static int mock_tls(void *ctx) { ((struct mock *)ctx)->tls_called++; return 0; }
static int mock_pair(void *ctx) { ((struct mock *)ctx)->pair_called++; return 0; }

#define QUERY_OK "<plist><dict><key>Type</key><string>com.apple.mobile.lockdown</string></dict></plist>"
#define SESS_SSL "<plist><dict><key>EnableSessionSSL</key><true/></dict></plist>"
#define SESS_NOSSL "<plist><dict><key>Request</key><string>StartSession</string></dict></plist>"
#define SERVICE_OK "<plist><dict><key>Port</key><integer>49152</integer></dict></plist>"
#define SESS_ERR "<plist><dict><key>Error</key><string>InvalidHostID</string></dict></plist>"

static struct mock mk(const char **replies, int n)
{
    struct mock m;
    memset(&m, 0, sizeof m);
    m.replies = replies;
    m.nreplies = n;
    return m;
}

int main(void)
{
    int port;

    /* happy path, device asks for TLS */
    {
        const char *r[] = {QUERY_OK, SESS_SSL, SERVICE_OK};
        struct mock m = mk(r, 3);
        lockdown_transport t = {&m, mock_read, mock_write, mock_tls, mock_pair};
        int rc = lockdown_session(&t, "HID", "BUID", "com.apple.carkit", &port);
        assert(rc == LOCKDOWN_CLIENT_OK && port == 49152);
        assert(m.pair_called == 1 && m.tls_called == 1);
    }

    /* device does not ask for SSL: TLS hook must not fire */
    {
        const char *r[] = {QUERY_OK, SESS_NOSSL, SERVICE_OK};
        struct mock m = mk(r, 3);
        lockdown_transport t = {&m, mock_read, mock_write, mock_tls, NULL};
        int rc = lockdown_session(&t, "HID", "BUID", "com.apple.carkit", &port);
        assert(rc == LOCKDOWN_CLIENT_OK && port == 49152 && m.tls_called == 0);
    }

    /* StartSession returns an Error -> denied, no StartService */
    {
        const char *r[] = {QUERY_OK, SESS_ERR};
        struct mock m = mk(r, 2);
        lockdown_transport t = {&m, mock_read, mock_write, mock_tls, NULL};
        int rc = lockdown_session(&t, "HID", "BUID", "com.apple.carkit", &port);
        assert(rc == LOCKDOWN_CLIENT_DENIED && port == 0);
    }

    /* device demands TLS but no start_tls hook -> NOTLS */
    {
        const char *r[] = {QUERY_OK, SESS_SSL};
        struct mock m = mk(r, 2);
        lockdown_transport t = {&m, mock_read, mock_write, NULL, NULL};
        int rc = lockdown_session(&t, "HID", "BUID", "com.apple.carkit", &port);
        assert(rc == LOCKDOWN_CLIENT_NOTLS && port == 0);
    }

    printf("lockdown_client: all ok\n");
    return 0;
}
