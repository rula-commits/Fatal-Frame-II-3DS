/* See shape_core_3ds.h. */
#include <3ds.h>
#include <string.h>
#include "shape_core_3ds.h"

#define LOOKS 3000 /* some 20 microseconds */
#define JOBS 2048u /* a power of two; a heavy picture has some 1200 */
typedef struct
{
    void    (*fn)(void *);
    uintptr_t from, to;
    uint32_t  pad;
    uint8_t   data[SHAPE_ROOM];
} Job;
static Job        s_jobs[JOBS];
static uint32_t   s_head, s_tail; /* put in by the game's thread; finished by the other */
static uint32_t   s_sleeping, s_quit, s_busy, s_waited;
static int        s_on;
static int (*s_idle)(void);
static LightEvent s_wake;
static Thread     s_thread;

static void Worker(void *unused)
{
    (void)unused;
    uint32_t at = 0;
    while (!__atomic_load_n(&s_quit, __ATOMIC_ACQUIRE))
    {
        if (at == __atomic_load_n(&s_head, __ATOMIC_ACQUIRE))
        {
            /* More comes soon in the middle of a picture: look again before sleeping. */
            int (*const idle)(void) = __atomic_load_n(&s_idle, __ATOMIC_ACQUIRE);
            const int   on = __atomic_load_n(&s_on, __ATOMIC_ACQUIRE);
            const u64   from = svcGetSystemTick();
            int looks = 0, did = 0;
            while (looks < LOOKS && at == __atomic_load_n(&s_head, __ATOMIC_ACQUIRE))
            {
                if (idle != NULL && on && idle()) { did = 1; looks = 0; continue; }
                if (did) break;
                __asm__ volatile("yield");
                looks++;
            }
            if (did) __atomic_add_fetch(&s_busy, (uint32_t)((svcGetSystemTick() - from) >> 6), __ATOMIC_RELAXED);
            if (looks < LOOKS) continue;
            __atomic_store_n(&s_sleeping, 1, __ATOMIC_SEQ_CST);
            if (idle != NULL && on && idle()) { /* it came just now */ }
            else if (at == __atomic_load_n(&s_head, __ATOMIC_SEQ_CST) && !__atomic_load_n(&s_quit, __ATOMIC_ACQUIRE))
            {
                LightEvent_Wait(&s_wake);
            }
            __atomic_store_n(&s_sleeping, 0, __ATOMIC_RELEASE);
            continue;
        }
        const u64 from = svcGetSystemTick();
        while (at != __atomic_load_n(&s_head, __ATOMIC_ACQUIRE))
        {
            Job *const j = &s_jobs[at & (JOBS - 1)];
            j->fn(j->data);
            at++;
            __atomic_store_n(&s_tail, at, __ATOMIC_RELEASE);
        }
        __atomic_add_fetch(&s_busy, (uint32_t)((svcGetSystemTick() - from) >> 6), __ATOMIC_RELAXED);
    }
}

int ShapeCoreStart(void)
{
    if (s_thread != NULL) return 1;
    LightEvent_Init(&s_wake, RESET_ONESHOT);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* Below the mixer there, which must never wait. */
    s_thread = threadCreate(Worker, NULL, 16 * 1024, prio < 0x3e ? prio + 2 : 0x3f, 3, false);
    s_on = s_thread != NULL;
    return s_on;
}
void ShapeCoreStop(void)
{
    if (s_thread == NULL) return;
    ShapeWait();
    s_on = 0;
    __atomic_store_n(&s_quit, 1, __ATOMIC_RELEASE);
    LightEvent_Signal(&s_wake);
    if (R_SUCCEEDED(threadJoin(s_thread, 1000000000ull))) threadFree(s_thread);
    s_thread = NULL;
}
int  ShapeCoreOn(void) { return s_on; }
void ShapeCoreSetOn(int on)
{
    if (s_thread == NULL) return;
    ShapeWait();
    s_on = on;
}

static void WaitUntil(uint32_t mark)
{
    if ((int32_t)(__atomic_load_n(&s_tail, __ATOMIC_ACQUIRE) - mark) >= 0) return;
    const u64 from = svcGetSystemTick();
    for (int looks = 0; (int32_t)(__atomic_load_n(&s_tail, __ATOMIC_ACQUIRE) - mark) < 0; looks++)
    {
        if (looks > 2000) svcSleepThread(20000);
    }
    s_waited += (uint32_t)((svcGetSystemTick() - from) >> 6);
}

void *ShapeAlloc(void (*fn)(void *), uintptr_t from, uintptr_t to)
{
    WaitUntil(s_head - (JOBS - 1)); /* its place must be free */
    Job *const j = &s_jobs[s_head & (JOBS - 1)];
    j->fn = fn;
    j->from = from;
    j->to = to;
    return j->data;
}
void ShapeSend(void)
{
    __atomic_store_n(&s_head, s_head + 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&s_sleeping, __ATOMIC_SEQ_CST)) LightEvent_Signal(&s_wake);
}
struct Range { const void *p; uint32_t bytes; };
static void RunFlush(void *what)
{
    const struct Range *r = (const struct Range *)what;
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)r->p, r->bytes);
}
void ShapeFlush(const void *p, uint32_t bytes)
{
    struct Range *r = (struct Range *)ShapeAlloc(RunFlush, 0, 0);
    r->p = p;
    r->bytes = bytes;
    ShapeSend();
}
uint32_t ShapeMark(void) { return s_head; }
int  ShapeReached(uint32_t mark) { return (int32_t)(__atomic_load_n(&s_tail, __ATOMIC_ACQUIRE) - mark) >= 0; }
void ShapeCoreIdle(int (*idle)(void)) { __atomic_store_n(&s_idle, idle, __ATOMIC_RELEASE); }
void ShapeNudge(void)
{
    if (__atomic_load_n(&s_sleeping, __ATOMIC_SEQ_CST)) LightEvent_Signal(&s_wake);
}
void ShapeWaitMark(uint32_t mark)
{
    for (int looks = 0; (int32_t)(__atomic_load_n(&s_tail, __ATOMIC_ACQUIRE) - mark) < 0; looks++)
    {
        if (looks > 2000) svcSleepThread(20000);
    }
}
void ShapeWait(void) { WaitUntil(s_head); }
void ShapeWaitFor(const void *p)
{
    const uintptr_t at = (uintptr_t)p;
    const uint32_t  done = __atomic_load_n(&s_tail, __ATOMIC_ACQUIRE);
    for (uint32_t i = s_head; i != done; i--) /* the newest first: waiting for it is enough */
    {
        const Job *j = &s_jobs[(i - 1) & (JOBS - 1)];
        if (at >= j->from && at <= j->to)
        {
            WaitUntil(i);
            return;
        }
    }
}
uint32_t ShapeBusy(void) { return __atomic_load_n(&s_busy, __ATOMIC_RELAXED); }
uint32_t ShapeWaited(void) { return s_waited; }
