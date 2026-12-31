/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for the CarPlay lifecycle policy (app.c) against a mock
 * backend. No hardware: the backend is a function-pointer seam, so every
 * branch and the resource orderings are exercised here off-car. */
#include "app.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Mock backend: records each call as a short token, and can be told to fail a
 * given operation (acquire/release by a resource bitmask). */
struct mock {
    char log[64][8];
    unsigned n;
    unsigned fail_start, fail_stop, fail_promote; /* 1 = fail */
    unsigned fail_acquire, fail_release;          /* bitmask of resources */
};
static void rec(struct mock *m, const char *tok)
{ assert(m->n < 64); strncpy(m->log[m->n], tok, sizeof(m->log[0]) - 1); m->log[m->n][sizeof(m->log[0]) - 1] = 0; ++m->n; }
static char rchar(enum cp_app_resource r)
{ return r == CP_APP_DISPLAY ? 'D' : r == CP_APP_AUDIO ? 'A' : r == CP_APP_INPUT ? 'I' : 'Q'; }

static int m_start(void *c, uint32_t g)   { (void)g; struct mock *m = c; rec(m, "start");  return m->fail_start ? -1 : 0; }
static int m_stop(void *c, uint32_t g)    { (void)g; struct mock *m = c; rec(m, "stop");   return m->fail_stop ? -1 : 0; }
static int m_promote(void *c, uint32_t g) { (void)g; struct mock *m = c; rec(m, "promo");  return m->fail_promote ? -1 : 0; }
static int m_acquire(void *c, enum cp_app_resource r)
{ struct mock *m = c; char t[4] = {'a', ':', rchar(r), 0}; rec(m, t); return (m->fail_acquire & (unsigned)r) ? -1 : 0; }
static int m_release(void *c, enum cp_app_resource r)
{ struct mock *m = c; char t[4] = {'r', ':', rchar(r), 0}; rec(m, t); return (m->fail_release & (unsigned)r) ? -1 : 0; }

static const struct cp_app_backend BACKEND = {
    NULL, m_start, m_stop, m_acquire, m_release, m_promote
};
static struct cp_app_backend backend_for(struct mock *m)
{ struct cp_app_backend b = BACKEND; b.context = m; return b; }

/* Assert the tail of the log (from `from`) equals `want`. */
static void expect_log(struct mock *m, unsigned from, const char *const *want, unsigned n)
{
    assert(m->n - from == n);
    for (unsigned i = 0; i < n; ++i) assert(strcmp(m->log[from + i], want[i]) == 0);
}

/* Full happy path to ACTIVE, then phone unplug tears the session down. Proves
 * the acquire order (quiet, display, audio, input) and the teardown order (stop,
 * then release input, audio, display, and un-quiet last). */
static void test_happy_and_teardown(void)
{
    struct mock m; struct cp_app a; struct cp_app_backend b;
    memset(&m, 0, sizeof m); b = backend_for(&m);
    assert(cp_app_init(&a, &b, 100) == 0 && a.state == CP_APP_IDLE);
    assert(cp_app_source(&a, 1, 101) == 0 && a.state == CP_APP_WAIT_PHONE);
    assert(cp_app_phone(&a, 1, 102) == 0 && a.state == CP_APP_STARTING && a.generation == 1);
    { const char *w[] = {"start"}; expect_log(&m, 0, w, 1); }
    assert(cp_app_authenticated(&a, 1, 103) == 0 && a.authenticated);
    assert(cp_app_first_frame(&a, 1, 104) == 0 && a.state == CP_APP_ACTIVE && a.frame_ready);
    { const char *w[] = {"a:Q", "a:D", "a:A", "a:I", "promo"}; expect_log(&m, 1, w, 5); }
    /* phone goes away: session must stop, surfaces release in reverse, un-quiet last */
    assert(cp_app_phone(&a, 0, 105) == 0 && a.state == CP_APP_WAIT_PHONE);
    { const char *w[] = {"stop", "r:I", "r:A", "r:D", "r:Q"}; expect_log(&m, 6, w, 5); }
    assert(a.resources == 0 && !a.authenticated && !a.frame_ready);
}

/* A stale generation token is ignored, never applied to the current session. */
static void test_generation_guard(void)
{
    struct mock m; struct cp_app a; struct cp_app_backend b;
    memset(&m, 0, sizeof m); b = backend_for(&m);
    assert(cp_app_init(&a, &b, 200) == 0);
    assert(cp_app_source(&a, 1, 200) == 0);
    assert(cp_app_phone(&a, 1, 201) == 0 && a.generation == 1);
    assert(cp_app_authenticated(&a, 2, 202) == 1 && !a.authenticated);   /* wrong gen rejected */
    assert(cp_app_first_frame(&a, 2, 203) == 1 && a.state == CP_APP_STARTING);
    assert(cp_app_authenticated(&a, 1, 204) == 0 && a.authenticated);    /* right gen applied */
}

/* STARTING that never authenticates times out at the deadline -> BLOCKED. */
static void test_deadline_timeout(void)
{
    struct mock m; struct cp_app a; struct cp_app_backend b;
    memset(&m, 0, sizeof m); b = backend_for(&m);
    assert(cp_app_init(&a, &b, 300) == 0);
    assert(cp_app_source(&a, 1, 300) == 0);
    assert(cp_app_phone(&a, 1, 301) == 0 && a.state == CP_APP_STARTING);
    assert(cp_app_tick(&a, 1000) == 0 && a.state == CP_APP_STARTING);    /* before deadline */
    assert(cp_app_tick(&a, 301 + 30000) == 0 && a.state == CP_APP_BLOCKED);
    { const char *w[] = {"start", "stop"}; expect_log(&m, 0, w, 2); }    /* no surfaces held */
}

/* A failed start blocks; an explicit retry starts a fresh generation. */
static void test_start_fail_then_retry(void)
{
    struct mock m; struct cp_app a; struct cp_app_backend b;
    memset(&m, 0, sizeof m); b = backend_for(&m);
    assert(cp_app_init(&a, &b, 500) == 0);
    assert(cp_app_source(&a, 1, 500) == 0);
    m.fail_start = 1;
    assert(cp_app_phone(&a, 1, 501) == -1 && a.state == CP_APP_BLOCKED && a.session == 0);
    m.fail_start = 0;
    assert(cp_app_retry(&a, 502) == 0 && a.state == CP_APP_STARTING && a.generation == 2);
}

/* A release that fails during teardown is fatal: FAULT, and the policy then
 * refuses further work. */
static void test_release_failure_is_fault(void)
{
    struct mock m; struct cp_app a; struct cp_app_backend b;
    memset(&m, 0, sizeof m); b = backend_for(&m);
    assert(cp_app_init(&a, &b, 400) == 0);
    assert(cp_app_source(&a, 1, 400) == 0);
    assert(cp_app_phone(&a, 1, 401) == 0);
    assert(cp_app_authenticated(&a, 1, 402) == 0);
    assert(cp_app_first_frame(&a, 1, 403) == 0 && a.state == CP_APP_ACTIVE);
    m.fail_release = CP_APP_INPUT;                 /* releasing input will fail */
    assert(cp_app_focus_lost(&a, 404) == -1 && a.state == CP_APP_FAULT);
    assert(cp_app_source(&a, 1, 405) == -1);       /* FAULT is terminal */
}

int main(void)
{
    test_happy_and_teardown();
    test_generation_guard();
    test_deadline_timeout();
    test_start_fail_then_retry();
    test_release_failure_is_fault();
    printf("cpl app self-test OK\n");
    return 0;
}
