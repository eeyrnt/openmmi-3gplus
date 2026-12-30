/* Host self-test for the CDC-NCM codec: parse GET_NTB_PARAMETERS, build NTB16
 * blocks (single and multi), parse them back, and check round-trips + rejects.
 * No USB, no identity. */
#include "ncm.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

struct collected {
    int n;
    size_t len[8];
    uint8_t buf[8][1600];
};

static void collect(void *user, const uint8_t *frame, size_t len)
{
    struct collected *c = user;
    if (c->n < 8 && len <= sizeof c->buf[0]) {
        memcpy(c->buf[c->n], frame, len);
        c->len[c->n] = len;
    }
    c->n++;
}

int main(void)
{
    struct ncm_params p;
    struct collected c;

    /* 1. GET_NTB_PARAMETERS parse */
    uint8_t pb[NCM_NTB_PARAMETERS_LEN];
    memset(pb, 0, sizeof pb);
    put16(pb + 0, NCM_NTB_PARAMETERS_LEN);
    put16(pb + 2, 1);          /* NTB16 supported */
    put32(pb + 4, 16384);      /* in_max */
    put16(pb + 8, 4);          /* in_divisor */
    put16(pb + 12, 4);         /* in_alignment */
    put32(pb + 16, 16384);     /* out_max */
    put16(pb + 20, 4);         /* out_divisor */
    put16(pb + 24, 4);         /* out_alignment */
    assert(ncm_params_parse(pb, sizeof pb, &p) == 0);
    assert(p.out_max == 16384 && p.out_alignment == 4 && p.out_divisor == 4);
    assert(ncm_params_parse(pb, 10, &p) == -1);          /* short */
    uint8_t pb2[NCM_NTB_PARAMETERS_LEN];
    memcpy(pb2, pb, sizeof pb2); put16(pb2 + 2, 0);       /* no NTB16 */
    assert(ncm_params_parse(pb2, sizeof pb2, &p) == -1);
    assert(ncm_params_parse(pb, sizeof pb, &p) == 0);     /* restore p */

    /* 2. single-frame round trip */
    uint8_t frame[64];
    for (int i = 0; i < 64; i++) frame[i] = (uint8_t)(i + 1);
    uint8_t out[2048]; size_t off;
    int tot = ncm_build_ntb16(&p, 7, sizeof frame, out, sizeof out, &off);
    assert(tot > 0 && off + sizeof frame == (size_t)tot);
    memcpy(out + off, frame, sizeof frame);
    memset(&c, 0, sizeof c);
    assert(ncm_parse_transfer(out, (size_t)tot, collect, &c) == 1);
    assert(c.n == 1 && c.len[0] == 64 && memcmp(c.buf[0], frame, 64) == 0);

    /* 3. multi-frame round trip, in order */
    uint8_t a[20], b[100], d[60];
    memset(a, 0xA1, sizeof a); memset(b, 0xB2, sizeof b); memset(d, 0xD3, sizeof d);
    const uint8_t *fr[3] = { a, b, d };
    size_t ln[3] = { 20, 100, 60 };
    uint8_t mo[2048];
    int mt = ncm_build_ntb16_multi(&p, 9, fr, ln, 3, mo, sizeof mo);
    assert(mt > 0);
    memset(&c, 0, sizeof c);
    assert(ncm_parse_transfer(mo, (size_t)mt, collect, &c) == 3);
    assert(c.n == 3);
    assert(c.len[0] == 20 && c.buf[0][0] == 0xA1);
    assert(c.len[1] == 100 && c.buf[1][0] == 0xB2);
    assert(c.len[2] == 60 && c.buf[2][0] == 0xD3);

    /* 4. fit respects cap */
    assert(ncm_ntb16_fit(&p, ln, 3, 16) == 0);    /* nothing fits a tiny cap */
    assert(ncm_ntb16_fit(&p, ln, 3, 2048) == 3);  /* all three fit */

    /* 5. a non-NTB16 transfer is rejected */
    uint8_t junk[32];
    memset(junk, 'X', sizeof junk);
    memset(&c, 0, sizeof c);
    assert(ncm_parse_transfer(junk, sizeof junk, collect, &c) == -1);
    assert(c.n == 0);

    printf("ncm: all ok\n");
    return 0;
}
