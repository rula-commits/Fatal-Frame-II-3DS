/* See draw_core_3ds.h.  AGPL-3.0, like MioPan. */
#include <3ds.h>
#include <stddef.h>
#include "draw_core_3ds.h"

#define RING_WORDS (256u * 1024u) /* 1 MB */
#define WAKE_WORDS 2048u          /* enough waiting to be worth a wake-up */

typedef struct
{
    DrawFn   fn;    /* NULL: skip to the start of the ring */
    uint32_t words; /* of the whole record */
} Record;

static uint32_t s_ring[RING_WORDS] __attribute__((aligned(32)));
static uint32_t s_head, s_tail; /* words, never wrapped */
static uint32_t s_signalled;    /* head at the last wake-up */
static int      s_idle, s_quit, s_on, s_wanted = 1;
static Thread   s_thread;
static LightEvent   s_work;
static aptHookCookie s_hook;
static uint32_t s_busy, s_waited; /* system ticks / 64 */
static uint32_t s_busy_all;
uint32_t DrawCoreBusy(void) { return __atomic_load_n(&s_busy_all, __ATOMIC_RELAXED); }

static uint32_t Since(u64 t) { return (uint32_t)((svcGetSystemTick() - t) >> 6); }
static uint32_t s_waited_all;
static void AddWait(u64 t)
{
    const uint32_t d = Since(t);
    __atomic_add_fetch(&s_waited, d, __ATOMIC_RELAXED);
    s_waited_all += d; /* one thread only */
}
uint32_t DrawCoreWaited(void) { return s_waited_all; }

/* From the drawing core: ticks / 64 it spent waiting for the screen or the chip. */
void DrawCoreIdled(uint32_t d)
{
    __atomic_sub_fetch(&s_busy, d, __ATOMIC_RELAXED);
    __atomic_sub_fetch(&s_busy_all, d, __ATOMIC_RELAXED);
}

void DrawCoreTakeStats(uint32_t *busy, uint32_t *waited)
{
    *busy = __atomic_exchange_n(&s_busy, 0, __ATOMIC_RELAXED);
    *waited = __atomic_exchange_n(&s_waited, 0, __ATOMIC_RELAXED);
}

static void (*s_between)(void);
void DrawCoreBetween(void (*fn)(void)) { __atomic_store_n(&s_between, fn, __ATOMIC_RELEASE); }
static inline void Between(void)
{
    void (*fn)(void) = __atomic_load_n(&s_between, __ATOMIC_ACQUIRE);
    if (fn != NULL)
    {
        fn();
    }
}

static uint32_t s_running; /* the call being carried out: its address, for the watchdog */
uint32_t DrawCoreRunning(uint32_t *left)
{
    *left = __atomic_load_n(&s_head, __ATOMIC_RELAXED) - __atomic_load_n(&s_tail, __ATOMIC_RELAXED);
    return __atomic_load_n(&s_running, __ATOMIC_RELAXED);
}

static void Run(void *unused)
{
    (void)unused;
    uint32_t tail = __atomic_load_n(&s_tail, __ATOMIC_ACQUIRE);
    u64      woke = svcGetSystemTick();
    for (;;)
    {
        if (tail == __atomic_load_n(&s_head, __ATOMIC_ACQUIRE))
        {
            if (__atomic_load_n(&s_quit, __ATOMIC_ACQUIRE))
            {
                return;
            }
            const u64 slept = svcGetSystemTick();
            /* Calls come one by one through a picture.  Look again a few times before
             * going to sleep, so the game's core rarely has to wake this one. */
            int looks = 0;
            while (looks < 40 && tail == __atomic_load_n(&s_head, __ATOMIC_ACQUIRE) &&
                   !__atomic_load_n(&s_quit, __ATOMIC_ACQUIRE))
            {
                Between();
                svcSleepThread(50000);
                looks++;
            }
            __atomic_add_fetch(&s_busy, (uint32_t)((slept - woke) >> 6), __ATOMIC_RELAXED);
            __atomic_add_fetch(&s_busy_all, (uint32_t)((slept - woke) >> 6), __ATOMIC_RELAXED);
            __atomic_store_n(&s_idle, 1, __ATOMIC_SEQ_CST);
            /* one more look: a call sent before the line above woke nobody */
            if (tail == __atomic_load_n(&s_head, __ATOMIC_SEQ_CST) &&
                !__atomic_load_n(&s_quit, __ATOMIC_SEQ_CST))
            {
                LightEvent_Wait(&s_work);
            }
            __atomic_store_n(&s_idle, 0, __ATOMIC_SEQ_CST);
            woke = svcGetSystemTick();
            continue;
        }
        Between();
        Record *r = (Record *)(s_ring + tail % RING_WORDS);
        const uint32_t words = r->words;
        if (r->fn != NULL)
        {
            __atomic_store_n(&s_running, (uint32_t)r->fn, __ATOMIC_RELAXED);
            r->fn(r + 1);
            __atomic_store_n(&s_running, 0u, __ATOMIC_RELAXED);
        }
        tail += words;
        __atomic_store_n(&s_tail, tail, __ATOMIC_RELEASE);
    }
}

static void Wake(void)
{
    if (__atomic_load_n(&s_idle, __ATOMIC_SEQ_CST))
    {
        LightEvent_Signal(&s_work);
    }
}

/* HOME, sleep and power off take the graphics chip away: let the other core
 * finish with it first. */
static void AptEvent(APT_HookType type, void *unused)
{
    (void)unused;
    if (type == APTHOOK_ONSUSPEND || type == APTHOOK_ONSLEEP || type == APTHOOK_ONEXIT)
    {
        DrawCoreDrain();
    }
}

int DrawCoreStart(void)
{
    static int tried;
    if (tried)
    {
        return -1;
    }
    tried = 1;
    bool n3ds = false;
    APT_CheckNew3DS(&n3ds);
    if (!n3ds)
    {
        return 0;
    }
    LightEvent_Init(&s_work, RESET_ONESHOT);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* One step below the mixer of pictures, which shares the core. */
    s_thread = threadCreate(Run, NULL, 64 * 1024, prio, 2, false);
    s_on = s_thread != NULL && s_wanted;
    if (s_thread != NULL)
    {
        aptHook(&s_hook, AptEvent, NULL);
    }
    return s_thread != NULL;
}

void DrawCoreStop(void)
{
    if (s_thread == NULL)
    {
        return;
    }
    DrawCoreDrain();
    s_on = 0;
    __atomic_store_n(&s_quit, 1, __ATOMIC_SEQ_CST);
    LightEvent_Signal(&s_work);
    if (R_SUCCEEDED(threadJoin(s_thread, 2000000000ull))) threadFree(s_thread); /* else it still runs */
    s_thread = NULL;
    aptUnhook(&s_hook);
}

int DrawCoreOn(void) { return s_on; }

void DrawCoreSetOn(int on)
{
    DrawCoreDrain();
    s_wanted = on;
    s_on = s_thread != NULL && on;
}

uint32_t DrawCoreMark(void) { return s_head; }

void DrawCoreWait(uint32_t mark)
{
    const u64 t = svcGetSystemTick();
    while ((int32_t)(__atomic_load_n(&s_tail, __ATOMIC_ACQUIRE) - mark) < 0)
    {
        Wake();
        svcSleepThread(200000);
    }
    AddWait(t);
}

void DrawCoreFence(uint32_t mark)
{
    if ((int32_t)(__atomic_load_n(&s_tail, __ATOMIC_ACQUIRE) - mark) >= 0)
    {
        return;
    }
    const u64 t = svcGetSystemTick();
    for (int looks = 0; (int32_t)(__atomic_load_n(&s_tail, __ATOMIC_ACQUIRE) - mark) < 0; looks++)
    {
        Wake();
        if (looks > 400)
        {
            svcSleepThread(20000);
        }
    }
    AddWait(t);
}

void DrawCoreDrain(void) { DrawCoreWait(s_head); }

/* Waits for `words` of room starting at the head. */
static void Room(uint32_t words)
{
    if (s_head + words - __atomic_load_n(&s_tail, __ATOMIC_ACQUIRE) <= RING_WORDS)
    {
        return; /* asking the clock costs more than this */
    }
    const u64 t = svcGetSystemTick();
    while (s_head + words - __atomic_load_n(&s_tail, __ATOMIC_ACQUIRE) > RING_WORDS)
    {
        Wake();
        svcSleepThread(100000);
    }
    AddWait(t);
}

static Record *s_record; /* being filled */

void *DrawCoreAlloc(DrawFn fn, uint32_t bytes)
{
    const uint32_t words = ((uint32_t)sizeof(Record) + bytes + 7u) / 8u * 2u;
    if (words > RING_WORDS / 2)
    {
        return NULL;
    }
    if (!s_on)
    {
        /* Everything sent has run and the other core sleeps: the start of the
         * ring serves as a place to fill, and the marks stay where they are. */
        s_record = (Record *)s_ring;
    }
    else
    {
        const uint32_t at = s_head % RING_WORDS;
        if (at + words > RING_WORDS)
        {
            const uint32_t rest = RING_WORDS - at;
            Room(rest);
            Record *pad = (Record *)(s_ring + at);
            pad->fn = NULL;
            pad->words = rest;
            __atomic_store_n(&s_head, s_head + rest, __ATOMIC_SEQ_CST);
        }
        Room(words);
        s_record = (Record *)(s_ring + s_head % RING_WORDS);
    }
    s_record->fn = fn;
    s_record->words = words;
    return s_record + 1;
}

void DrawCoreSend(int urgent)
{
    Record *r = s_record;
    if (r == NULL)
    {
        return;
    }
    s_record = NULL;
    if (!s_on)
    {
        r->fn(r + 1);
        return;
    }
    __atomic_store_n(&s_head, s_head + r->words, __ATOMIC_SEQ_CST);
    if (urgent || s_head - s_signalled >= WAKE_WORDS)
    {
        s_signalled = s_head;
        Wake();
    }
}
