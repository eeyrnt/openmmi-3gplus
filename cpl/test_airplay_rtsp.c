/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for cpl/airplay_rtsp. Feeds RTSP requests (whole, byte-by-byte,
 * and pipelined), checks the parsed fields and the built response, and checks a
 * handful of malformed inputs are rejected.
 */
#include "airplay_rtsp.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

struct seen {
    int count;
    char method[24], path[512], type[128], protocol[16];
    uint32_t cseq;
    int has_cseq;
    unsigned char body[256];
    size_t length;
};

static int on_request(void *c, const struct cp_rtsp_request *r)
{
    struct seen *s = c;
    s->count++;
    memcpy(s->method, r->method, sizeof s->method);
    memcpy(s->path, r->path, sizeof s->path);
    memcpy(s->type, r->content_type, sizeof s->type);
    memcpy(s->protocol, r->protocol, sizeof s->protocol);
    s->cseq = r->cseq;
    s->has_cseq = r->has_cseq;
    s->length = r->length;
    if (r->length <= sizeof s->body) memcpy(s->body, r->body, r->length);
    return 0;
}

static const char REQ[] =
    "SETUP rtsp://1/stream RTSP/1.0\r\n"
    "CSeq: 3\r\n"
    "Content-Type: application/x-apple-binary-plist\r\n"
    "Content-Length: 5\r\n"
    "\r\n"
    "HELLO";

static void test_parse_and_response(void)
{
    struct seen s = {0};
    struct cp_rtsp *p = cp_rtsp_create(on_request, &s);
    struct cp_rtsp_request req;
    unsigned char out[512];
    size_t written = 0;
    assert(p);

    assert(cp_rtsp_feed(p, (const unsigned char *)REQ, sizeof REQ - 1) == 0);
    assert(s.count == 1);
    assert(strcmp(s.method, "SETUP") == 0);
    assert(strcmp(s.path, "rtsp://1/stream") == 0);
    assert(strcmp(s.protocol, "RTSP/1.0") == 0);
    assert(s.has_cseq && s.cseq == 3);
    assert(strcmp(s.type, "application/x-apple-binary-plist") == 0);
    assert(s.length == 5 && memcmp(s.body, "HELLO", 5) == 0);

    /* build a response against the parsed request shape */
    memset(&req, 0, sizeof req);
    strcpy(req.protocol, "RTSP/1.0");
    req.has_cseq = 1; req.cseq = 3;
    assert(cp_rtsp_response(&req, 200, "text/plain", (const unsigned char *)"ok", 2,
                            out, sizeof out, &written) == 0);
    out[written] = 0;
    assert(strstr((char *)out, "RTSP/1.0 200 OK\r\n"));
    assert(strstr((char *)out, "CSeq: 3\r\n"));
    assert(strstr((char *)out, "Content-Type: text/plain\r\n"));
    assert(strstr((char *)out, "Content-Length: 2\r\n\r\nok"));

    cp_rtsp_destroy(p);
    printf("  rtsp parse + response ok\n");
}

static void test_bytewise_and_pipelined(void)
{
    struct seen s = {0};
    struct cp_rtsp *p = cp_rtsp_create(on_request, &s);
    size_t i;
    assert(p);
    /* one byte at a time must reassemble */
    for (i = 0; i < sizeof REQ - 1; i++)
        assert(cp_rtsp_feed(p, (const unsigned char *)REQ + i, 1) == 0);
    assert(s.count == 1 && s.length == 5);
    cp_rtsp_destroy(p);

    /* two requests in one feed -> two callbacks */
    s.count = 0;
    p = cp_rtsp_create(on_request, &s);
    assert(p);
    {
        unsigned char two[2 * (sizeof REQ - 1)];
        memcpy(two, REQ, sizeof REQ - 1);
        memcpy(two + sizeof REQ - 1, REQ, sizeof REQ - 1);
        assert(cp_rtsp_feed(p, two, sizeof two) == 0);
    }
    assert(s.count == 2);
    cp_rtsp_destroy(p);
    printf("  rtsp bytewise + pipelined ok\n");
}

static void test_rejections(void)
{
    struct seen s;
    struct cp_rtsp *p;
    /* lowercase method is not allowed */
    const char *bad_method = "setup rtsp://1 RTSP/1.0\r\nCSeq: 1\r\n\r\n";
    /* transfer-encoding is rejected outright */
    const char *bad_te = "GET / RTSP/1.0\r\nTransfer-Encoding: chunked\r\n\r\n";
    /* duplicate Content-Length */
    const char *dup_len = "GET / RTSP/1.0\r\nContent-Length: 0\r\nContent-Length: 0\r\n\r\n";

    s = (struct seen){0};
    p = cp_rtsp_create(on_request, &s);
    assert(cp_rtsp_feed(p, (const unsigned char *)bad_method, strlen(bad_method)) == -1);
    assert(s.count == 0);
    cp_rtsp_destroy(p);

    s = (struct seen){0};
    p = cp_rtsp_create(on_request, &s);
    assert(cp_rtsp_feed(p, (const unsigned char *)bad_te, strlen(bad_te)) == -1);
    cp_rtsp_destroy(p);

    s = (struct seen){0};
    p = cp_rtsp_create(on_request, &s);
    assert(cp_rtsp_feed(p, (const unsigned char *)dup_len, strlen(dup_len)) == -1);
    cp_rtsp_destroy(p);

    /* a request with no CSeq is still valid (has_cseq == 0) */
    s = (struct seen){0};
    p = cp_rtsp_create(on_request, &s);
    {
        const char *no_cseq = "GET / HTTP/1.1\r\nContent-Length: 0\r\n\r\n";
        assert(cp_rtsp_feed(p, (const unsigned char *)no_cseq, strlen(no_cseq)) == 0);
        assert(s.count == 1 && !s.has_cseq && strcmp(s.protocol, "HTTP/1.1") == 0);
    }
    cp_rtsp_destroy(p);
    printf("  rtsp rejections ok\n");
}

int main(void)
{
    test_parse_and_response();
    test_bytewise_and_pipelined();
    test_rejections();
    printf("cpl airplay_rtsp self-test OK\n");
    return 0;
}
