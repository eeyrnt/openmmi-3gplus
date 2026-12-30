/* Host self-test for the lockdown framing codec: build + parse a message,
 * check the round-trip, that a partial buffer asks for more, that two messages
 * back-to-back parse one at a time, and that a zero/over-max length is rejected
 * and an over-small output buffer fails. No stream I/O, no TLS. */
#include "lockdown_frame.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    uint8_t out[256];
    const uint8_t *pay;
    size_t paylen, consumed;

    const char *plist = "<plist><dict><key>Request</key><string>QueryType</string></dict></plist>";
    size_t n = strlen(plist);

    int total = lockdown_build((const uint8_t *)plist, n, out, sizeof out);
    assert(total == (int)(LOCKDOWN_HDR + n));

    /* whole message round-trips */
    assert(lockdown_parse(out, (size_t)total, &pay, &paylen, &consumed) == LOCKDOWN_OK);
    assert(paylen == n && consumed == (size_t)total && memcmp(pay, plist, n) == 0);

    /* a short buffer asks for more, consuming nothing */
    assert(lockdown_parse(out, 3, &pay, &paylen, &consumed) == LOCKDOWN_NEED_MORE);
    assert(consumed == 0);
    assert(lockdown_parse(out, (size_t)total - 1, &pay, &paylen, &consumed) == LOCKDOWN_NEED_MORE);

    /* two messages back-to-back: parse one, advance by consumed, parse the next */
    uint8_t two[256];
    memcpy(two, out, (size_t)total);
    int total2 = lockdown_build((const uint8_t *)"hi", 2, two + total, sizeof two - total);
    assert(total2 == LOCKDOWN_HDR + 2);
    assert(lockdown_parse(two, (size_t)(total + total2), &pay, &paylen, &consumed) == LOCKDOWN_OK);
    assert(consumed == (size_t)total);
    assert(lockdown_parse(two + consumed, (size_t)total2, &pay, &paylen, &consumed) == LOCKDOWN_OK);
    assert(paylen == 2 && memcmp(pay, "hi", 2) == 0);

    /* zero length and over-max length are rejected */
    uint8_t zero[4] = {0, 0, 0, 0};
    assert(lockdown_parse(zero, 4, &pay, &paylen, &consumed) == LOCKDOWN_BAD);
    uint8_t huge[4] = {0x7f, 0xff, 0xff, 0xff}; /* > LOCKDOWN_MAX */
    assert(lockdown_parse(huge, 4, &pay, &paylen, &consumed) == LOCKDOWN_BAD);

    /* build rejects zero length and an output buffer that is too small */
    assert(lockdown_build((const uint8_t *)plist, 0, out, sizeof out) == -1);
    assert(lockdown_build((const uint8_t *)plist, n, out, 4) == -1);

    printf("lockdown_frame: all ok\n");
    return 0;
}
