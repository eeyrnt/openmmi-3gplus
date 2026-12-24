/* Host-side driver for the BMW c64avc H.264 decoder (portable-C reference path).
 *
 * Reads an Annex-B .h264 file, feeds one NAL unit per call to c64avc, and writes
 * every decoded picture as packed NV12 (Y plane width*height, then interleaved
 * CbCr width*height/2) to the output file. Intended for bit-exact comparison
 * against FFmpeg's decoder on the host. NOT for the head unit.
 *
 * This file is original to OpenMMI-3G+ (GPL-3.0). It links against the c64avc
 * public API in c64avc.h; that decoder is third-party (GPL-3.0) and is fetched
 * at build time by build.sh, never vendored into this repository.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "c64avc.h"

static void *amalloc(size_t n) {
    void *p = NULL;
    if (posix_memalign(&p, 128, n)) { perror("posix_memalign"); exit(1); }
    memset(p, 0, n);
    return p;
}

/* strip trailing 0x00 (they belong to the next start code) */
static uint32_t trim(const uint8_t *p, uint32_t n) {
    while (n && p[n - 1] == 0x00) n--;
    return n;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s in.h264 out.nv12\n", argv[0]); return 2; }
    FILE *fi = fopen(argv[1], "rb");
    if (!fi) { perror("in"); return 1; }
    fseek(fi, 0, SEEK_END); long sz = ftell(fi); fseek(fi, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, fi) != (size_t)sz) { perror("read"); return 1; }
    fclose(fi);
    FILE *fo = fopen(argv[2], "wb");
    if (!fo) { perror("out"); return 1; }

    c64avc_cfg_t cfg; memset(&cfg, 0, sizeof cfg);
    cfg.l2_state   = amalloc(C64AVC_L2STATE_MIN); cfg.l2_state_bytes   = C64AVC_L2STATE_MIN;
    cfg.l2_scratch = amalloc(C64AVC_L2SCR_MIN);   cfg.l2_scratch_bytes = C64AVC_L2SCR_MIN;
    cfg.sdram      = amalloc(C64AVC_SDRAM_MIN);    cfg.sdram_bytes      = C64AVC_SDRAM_MIN;
    c64avc_dec_t *dec = c64avc_init(&cfg);
    if (!dec) { fprintf(stderr, "c64avc_init failed\n"); return 1; }
    fprintf(stderr, "c64avc %s\n", c64avc_version());

    int frames = 0, errs = 0, sps_shown = 0;
    long i = 0;
    /* find first start code 00 00 01 */
    while (i + 2 < sz && !(buf[i] == 0 && buf[i+1] == 0 && buf[i+2] == 1)) i++;
    while (i + 2 < sz) {
        long nal = i + 3;                 /* NAL byte 0 (header) */
        long j = nal;                     /* scan for next start code */
        while (j + 2 < sz && !(buf[j] == 0 && buf[j+1] == 0 && buf[j+2] == 1)) j++;
        long end = (j + 2 < sz) ? j : sz; /* NAL payload [nal, end) */
        uint32_t len = trim(buf + nal, (uint32_t)(end - nal));
        if (len) {
            c64avc_frame_t out; memset(&out, 0, sizeof out);
            int rc = c64avc_decode_nal(dec, buf + nal, len, (uint32_t)frames, &out);
            if (!sps_shown) {
                c64avc_sps_info_t s; c64avc_get_sps(dec, &s);
                if (s.valid) { fprintf(stderr, "sps profile=%u level=%u %ux%u refs=%u\n",
                               s.profile_idc, s.level_idc, s.disp_width, s.disp_height, s.num_ref_frames);
                    sps_shown = 1; }
            }
            if (rc < 0) { errs++; fprintf(stderr, "nal@%ld len=%u rc=%d (type=%u)\n", nal, len, rc, buf[nal] & 0x1f); }
            if (out.valid) {
                uint32_t r;
                for (r = 0; r < out.height; r++) fwrite(out.y + (size_t)r * out.y_stride, 1, out.width, fo);
                for (r = 0; r < out.height / 2; r++) fwrite(out.uv + (size_t)r * out.uv_stride, 1, out.width, fo);
                frames++;
            }
        }
        if (j + 2 >= sz) break;
        i = j;
    }
    fclose(fo);
    fprintf(stderr, "frames=%d errors=%d\n", frames, errs);
    return errs ? 1 : 0;
}
