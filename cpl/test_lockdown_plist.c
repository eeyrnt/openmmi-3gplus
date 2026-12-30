/* Host self-test for lockdown plist content: the three request builders carry
 * the right Request/keys, the XML extractors read string/integer/bool fields
 * and report absent keys, a too-small buffer fails, and a binary-plist reply is
 * flagged (-2) rather than mis-parsed. */
#include "lockdown_plist.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    char buf[512];
    char s[128];
    long i;
    int b;

    /* request builders */
    int n = lockdown_req_query_type(buf, sizeof buf);
    assert(n > 0 && strstr(buf, "<key>Request</key><string>QueryType</string>"));

    n = lockdown_req_start_session("HID-123", "BUID-456", buf, sizeof buf);
    assert(n > 0);
    assert(strstr(buf, "<string>StartSession</string>"));
    assert(strstr(buf, "<key>HostID</key><string>HID-123</string>"));
    assert(strstr(buf, "<key>SystemBUID</key><string>BUID-456</string>"));

    n = lockdown_req_start_service("com.apple.carkit", buf, sizeof buf);
    assert(n > 0 && strstr(buf, "<key>Service</key><string>com.apple.carkit</string>"));

    /* too small to hold the request */
    assert(lockdown_req_query_type(buf, 16) == -1);

    /* extractors over a sample reply */
    const char *reply =
        "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict>"
        "<key>Request</key><string>StartService</string>"
        "<key>Port</key><integer>49152</integer>"
        "<key>EnableServiceSSL</key><true/>"
        "<key>Type</key><string>com.apple.mobile.lockdown</string>"
        "</dict></plist>";
    size_t rlen = strlen(reply);

    assert(lockdown_plist_string(reply, rlen, "Type", s, sizeof s) == 1);
    assert(strcmp(s, "com.apple.mobile.lockdown") == 0);
    assert(lockdown_plist_integer(reply, rlen, "Port", &i) == 1 && i == 49152);
    assert(lockdown_plist_bool(reply, rlen, "EnableServiceSSL", &b) == 1 && b == 1);

    /* absent keys report 0, not an error */
    assert(lockdown_plist_string(reply, rlen, "Missing", s, sizeof s) == 0);
    assert(lockdown_plist_bool(reply, rlen, "EnableSessionSSL", &b) == 0);

    /* value does not fit the caller's buffer */
    assert(lockdown_plist_string(reply, rlen, "Type", s, 4) == -1);

    /* a binary-plist reply is flagged, not mis-read */
    const char bin[] = "bplist00\x00\x01\x02\x03";
    assert(lockdown_plist_string(bin, sizeof bin - 1, "Type", s, sizeof s) == -2);

    printf("lockdown_plist: all ok\n");
    return 0;
}
