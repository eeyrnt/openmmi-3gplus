/*
 * lockdown plist request builders and XML reply extractors. Request shapes and
 * field names follow Apple's lockdown protocol as the DiPlay reference uses it
 * (see lockdown_frame.c provenance). Bounded XML scan, no allocation.
 *
 * ponytail: naive XML scan (exact "<key>NAME</key>" match, then the next value
 * tag). Fine for lockdown's small machine-generated replies; a binary-plist
 * reply is detected and rejected (-2). Add a bplist reader if the device uses
 * one on the car.
 */
#include "lockdown_plist.h"

#include <stdio.h>
#include <string.h>

#define PLIST_HEAD \
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" \
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" " \
    "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n" \
    "<plist version=\"1.0\"><dict>"
#define PLIST_TAIL "</dict></plist>"

static int finish(size_t cap, int written)
{
    return (written < 0 || (size_t)written >= cap) ? -1 : written;
}

int lockdown_req_query_type(char *out, size_t cap)
{
    return finish(cap, snprintf(out, cap,
        PLIST_HEAD "<key>Request</key><string>QueryType</string>" PLIST_TAIL));
}

int lockdown_req_start_session(const char *host_id, const char *system_buid,
                               char *out, size_t cap)
{
    if (!host_id || !system_buid)
        return -1;
    return finish(cap, snprintf(out, cap,
        PLIST_HEAD
        "<key>Request</key><string>StartSession</string>"
        "<key>HostID</key><string>%s</string>"
        "<key>SystemBUID</key><string>%s</string>" PLIST_TAIL,
        host_id, system_buid));
}

int lockdown_req_start_service(const char *service, char *out, size_t cap)
{
    if (!service)
        return -1;
    return finish(cap, snprintf(out, cap,
        PLIST_HEAD
        "<key>Request</key><string>StartService</string>"
        "<key>Service</key><string>%s</string>" PLIST_TAIL,
        service));
}

/* strstr bounded to a buffer (no NUL assumption). */
static const char *find_bytes(const char *hay, size_t hlen,
                              const char *needle, size_t nlen)
{
    if (nlen == 0)
        return hay;
    if (hlen < nlen)
        return NULL;
    for (size_t i = 0; i + nlen <= hlen; i++)
        if (hay[i] == needle[0] && memcmp(hay + i, needle, nlen) == 0)
            return hay + i;
    return NULL;
}

/* Returns a pointer just past "<key>KEY</key>" in [xml,end), or NULL. */
static const char *after_key(const char *xml, const char *end, const char *key)
{
    char tag[128];
    int n = snprintf(tag, sizeof tag, "<key>%s</key>", key);
    if (n < 0 || (size_t)n >= sizeof tag)
        return NULL;
    const char *p = find_bytes(xml, (size_t)(end - xml), tag, (size_t)n);
    return p ? p + n : NULL;
}

static int is_binary_plist(const char *xml, size_t len)
{
    return len >= 8 && memcmp(xml, "bplist00", 8) == 0;
}

/* Skip XML whitespace. */
static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
        p++;
    return p;
}

int lockdown_plist_string(const char *xml, size_t len, const char *key,
                          char *val, size_t cap)
{
    if (is_binary_plist(xml, len))
        return -2;
    const char *end = xml + len;
    const char *p = after_key(xml, end, key);
    if (!p)
        return 0;
    p = skip_ws(p, end);
    static const char open[] = "<string>";
    if ((size_t)(end - p) < sizeof open - 1 || memcmp(p, open, sizeof open - 1) != 0)
        return -1;
    p += sizeof open - 1;
    const char *close = find_bytes(p, (size_t)(end - p), "</string>", 9);
    if (!close)
        return -1;
    size_t n = (size_t)(close - p);
    if (n + 1 > cap)
        return -1;
    memcpy(val, p, n);
    val[n] = '\0';
    return 1;
}

int lockdown_plist_integer(const char *xml, size_t len, const char *key, long *val)
{
    if (is_binary_plist(xml, len))
        return -2;
    const char *end = xml + len;
    const char *p = after_key(xml, end, key);
    if (!p)
        return 0;
    p = skip_ws(p, end);
    static const char open[] = "<integer>";
    if ((size_t)(end - p) < sizeof open - 1 || memcmp(p, open, sizeof open - 1) != 0)
        return -1;
    p += sizeof open - 1;
    const char *close = find_bytes(p, (size_t)(end - p), "</integer>", 10);
    if (!close || close == p)
        return -1;
    long v = 0;
    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    if (p == close)
        return -1;
    for (; p < close; p++) {
        if (*p < '0' || *p > '9')
            return -1;
        v = v * 10 + (*p - '0');
    }
    *val = neg ? -v : v;
    return 1;
}

int lockdown_plist_bool(const char *xml, size_t len, const char *key, int *val)
{
    if (is_binary_plist(xml, len))
        return -2;
    const char *end = xml + len;
    const char *p = after_key(xml, end, key);
    if (!p)
        return 0;
    p = skip_ws(p, end);
    if ((size_t)(end - p) >= 7 && memcmp(p, "<true/>", 7) == 0) {
        *val = 1;
        return 1;
    }
    if ((size_t)(end - p) >= 8 && memcmp(p, "<false/>", 8) == 0) {
        *val = 0;
        return 1;
    }
    return -1;
}
