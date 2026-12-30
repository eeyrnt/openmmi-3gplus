/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/airplay_rtsp -- strict, bounded RTSP/1.0 (and HTTP/1.1) request framer for
 * the AirPlay session the phone drives over the control channel: feed() parses a
 * request line + headers + body and fires the callback once per complete request
 * (pipelined requests supported), response() builds a well-formed reply echoing
 * CSeq. Hardened: ASCII-only, header/body size caps, no transfer-encoding, single
 * Content-Length/Type. Faithful port of the DiPlay-lineage cp_rtsp; parsing logic
 * untouched, only this header and the include path differ. Host-tested.
 */
#ifndef CPL_AIRPLAY_RTSP_H
#define CPL_AIRPLAY_RTSP_H
#include <stddef.h>
#include <stdint.h>
struct cp_rtsp;
struct cp_rtsp_request { char method[24],path[512],protocol[16],content_type[128];uint32_t cseq;int has_cseq;const unsigned char *body;size_t length; };
typedef int (*cp_rtsp_request_callback)(void *,const struct cp_rtsp_request *);
struct cp_rtsp *cp_rtsp_create(cp_rtsp_request_callback,void *);
int cp_rtsp_feed(struct cp_rtsp *,const unsigned char *,size_t);
int cp_rtsp_eof(struct cp_rtsp *);
void cp_rtsp_destroy(struct cp_rtsp *);
int cp_rtsp_response(const struct cp_rtsp_request *,unsigned status,const char *content_type,
    const unsigned char *body,size_t,unsigned char *out,size_t,size_t *written);
#endif
