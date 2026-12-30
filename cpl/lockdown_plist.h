/*
 * lockdown plist content, host side: builds the handful of request plists the
 * CarPlay bring-up sends to the iPhone's lockdown service and reads the few
 * fields their replies carry. The lockdown client sequences these through
 * lockdown_frame (the length prefix) over the usbmux stream, then the TLS
 * stream once the session is secured:
 *
 *   QueryType     -> reply Type = "com.apple.mobile.lockdown"
 *   StartSession  -> reply EnableSessionSSL=<true/> means "upgrade to TLS now"
 *   StartService  -> reply Port = <integer>, EnableServiceSSL optional
 *
 * Requests are Apple plist-1.0 XML (lockdown accepts XML). Replies are parsed
 * with a bounded XML scan -- no entity expansion, no recursion, no allocation.
 * A binary-plist reply (bplist00) is detected and reported, not guessed at.
 */
#ifndef CPL_LOCKDOWN_PLIST_H
#define CPL_LOCKDOWN_PLIST_H

#include <stddef.h>

/* Request builders. Write an XML plist into out (NUL-terminated) and return its
 * length (not counting the NUL), or -1 if it does not fit cap. host_id and
 * system_buid are the client's pairing identifiers; service is a reverse-DNS
 * name such as "com.apple.carkit". Values are inserted verbatim (they are
 * UUIDs / service ids with no XML-special characters). */
int lockdown_req_query_type(char *out, size_t cap);
int lockdown_req_start_session(const char *host_id, const char *system_buid,
                               char *out, size_t cap);
int lockdown_req_start_service(const char *service, char *out, size_t cap);

/* Response field extractors over an XML plist reply. Return:
 *    1  found (value written)
 *    0  key not present
 *   -1  malformed (value tag missing or unterminated)
 *   -2  the reply is a binary plist (bplist00); a binary reader is needed */
int lockdown_plist_string(const char *xml, size_t len, const char *key,
                          char *val, size_t cap);
int lockdown_plist_integer(const char *xml, size_t len, const char *key, long *val);
int lockdown_plist_bool(const char *xml, size_t len, const char *key, int *val);

#endif
