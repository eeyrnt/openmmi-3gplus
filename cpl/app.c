/* SPDX-License-Identifier: GPL-3.0-only
 * See app.h. AMI -> CarPlay lifecycle policy.
 * Faithful port of the DiPlay-lineage cp_app (johnsonliu51/audi-mmi3g-research,
 * r11/port/native/src/app.c). The state machine follows the reference; our only
 * change is the CP_APP_QUIET resource (see app.h), acquired first and released
 * last through the existing ordered seam. Actual K0742 source-event and resource
 * adapters remain on-car platform work. */
#include "app.h"
#include <string.h>
static int clock_ok(struct cp_app *a,uint64_t now)
{ if (!a || now<a->last) return -1;a->last=now;return 0; }
static int unwind(struct cp_app *a)
{
    /* Release surfaces in reverse, then un-quiet last: the OEM services (nav,
     * traffic) come back only once CarPlay has let go of every surface. */
    static const enum cp_app_resource order[]={CP_APP_INPUT,CP_APP_AUDIO,CP_APP_DISPLAY,CP_APP_QUIET};
    unsigned i;int failed=0;
    /* Stop media first, so nothing can use a surface after release. */
    if (a->session && a->backend.stop(a->backend.context,a->generation)) {
        a->state=CP_APP_FAULT;return -1;
    }
    a->session=0;
    for (i=0;i<4;++i) if (a->resources&order[i]) {
        if (a->backend.release(a->backend.context,order[i])) failed=1;
        else a->resources&=~(unsigned)order[i];
    }
    a->authenticated=a->frame_ready=0;a->deadline=0;
    if (failed) { a->state=CP_APP_FAULT;return -1; }return 0;
}
static int reconcile(struct cp_app *a,uint64_t now)
{
    if (a->state==CP_APP_FAULT) return -1;
    if (!a->ami || !a->phone) {
        if (unwind(a)) return -1;
        a->state=a->ami?CP_APP_WAIT_PHONE:CP_APP_IDLE;return 0;
    }
    if (a->state==CP_APP_STARTING || a->state==CP_APP_ACTIVE || a->state==CP_APP_BLOCKED) return 0;
    if (a->generation==UINT32_MAX) { a->state=CP_APP_FAULT;return -1; }
    ++a->generation;a->authenticated=a->frame_ready=0;
    if (a->backend.start(a->backend.context,a->generation)) { a->state=CP_APP_BLOCKED;return -1; }
    a->session=1;a->deadline=UINT64_MAX-now<30000?UINT64_MAX:now+30000;a->state=CP_APP_STARTING;return 0;
}
int cp_app_init(struct cp_app *a,const struct cp_app_backend *b,uint64_t now)
{
    if (!a || !b || !b->start || !b->stop || !b->acquire || !b->release || !b->promote) return -1;
    memset(a,0,sizeof(*a));a->backend=*b;a->last=now;return 0;
}
int cp_app_source(struct cp_app *a,int ami,uint64_t now)
{ if (clock_ok(a,now)) return -1;a->ami=!!ami;return reconcile(a,now); }
int cp_app_phone(struct cp_app *a,int phone,uint64_t now)
{ if (clock_ok(a,now)) return -1;a->phone=!!phone;return reconcile(a,now); }
static int pending(struct cp_app *a,uint32_t generation,uint64_t now)
{
    if (clock_ok(a,now)) return -1;
    if (!generation || generation!=a->generation || a->state!=CP_APP_STARTING || !a->session || !a->ami || !a->phone) return 1;
    if (now>=a->deadline) { cp_app_failed(a,generation,now);return -1; }return 0;
}
int cp_app_authenticated(struct cp_app *a,uint32_t generation,uint64_t now)
{ int rc=pending(a,generation,now);if (rc) return rc;a->authenticated=1;return 0; }
int cp_app_first_frame(struct cp_app *a,uint32_t generation,uint64_t now)
{
    /* Quiet the MMI's own heavy consumers first (free CPU before we pull and
     * promote frames), then take display, audio, input. */
    static const enum cp_app_resource order[]={CP_APP_QUIET,CP_APP_DISPLAY,CP_APP_AUDIO,CP_APP_INPUT};
    unsigned i;int rc=pending(a,generation,now);if (rc) return rc;
    if (!a->authenticated) return -1;
    for (i=0;i<4;++i) {
        if (a->backend.acquire(a->backend.context,order[i])) goto failed;
        a->resources|=order[i];
    }
    if (a->backend.promote(a->backend.context,generation)) goto failed;
    a->frame_ready=1;a->deadline=0;a->state=CP_APP_ACTIVE;return 0;
failed:
    if (!unwind(a)) a->state=CP_APP_BLOCKED;return -1;
}
int cp_app_failed(struct cp_app *a,uint32_t generation,uint64_t now)
{
    if (clock_ok(a,now)) return -1;
    if (!generation || generation!=a->generation || !a->session) return 1;
    if (unwind(a)) return -1;a->state=CP_APP_BLOCKED;return 0;
}
int cp_app_focus_lost(struct cp_app *a,uint64_t now)
{ if (clock_ok(a,now) || a->state==CP_APP_FAULT) return -1;if (unwind(a)) return -1;a->state=CP_APP_BLOCKED;return 0; }
int cp_app_retry(struct cp_app *a,uint64_t now)
{
    if (clock_ok(a,now) || a->state==CP_APP_FAULT || a->session || a->resources) return -1;
    if (a->state!=CP_APP_BLOCKED) return 1;
    a->state=a->ami?CP_APP_WAIT_PHONE:CP_APP_IDLE;return reconcile(a,now);
}
int cp_app_tick(struct cp_app *a,uint64_t now)
{
    if (clock_ok(a,now)) return -1;
    if (a->state==CP_APP_FAULT) return -1;
    if (a->state==CP_APP_STARTING && now>=a->deadline) return cp_app_failed(a,a->generation,now);
    return 0;
}
int cp_app_shutdown(struct cp_app *a,uint64_t now)
{ if (clock_ok(a,now)) return -1;a->ami=a->phone=0;if (unwind(a)) return -1;a->state=CP_APP_IDLE;return 0; }
