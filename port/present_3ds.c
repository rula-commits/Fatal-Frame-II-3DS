/* See present_3ds.h.  The chip writes each picture into one of four buffers of
 * ours: one on the screen, one before that, one that waits, one being written.  A thread mixes it with the one before, and the refresh interrupt shows
 * the mix, then half a beat later the picture itself.  AGPL-3.0, like MioPan. */
#include <3ds.h>
#include <stdint.h>
#include <string.h>
#include "present_3ds.h"
#include "draw_core_3ds.h"

#define ROW_BYTES (240 * 3)
/* The top screen lies on its side.  Buffers hold the 800-wide picture; a
 * 400-wide one uses the first half. */
#define MAX_BYTES (800 * ROW_BYTES)
#define BYTES(wide) ((wide) ? MAX_BYTES : MAX_BYTES / 2)

#define PICS 4
static u8 *s_pic[PICS];          /* whole pictures, written by the chip */
static u8 *s_mix[2];            /* mixes, written here: the gfx library's two */
static u8 *s_shown, *s_before;  /* on the screen now, and before that */
static u8 *s_last;              /* the newest whole picture */
static u8 *s_target;            /* the one the chip is writing */
static u8 *s_ready_mix, *s_ready_pic, *s_second;
static u32 s_vbl, s_second_at, s_next_at;
static unsigned s_queued, s_taken; /* pictures by number: given to the chip; shown or given up */
static unsigned s_ready_no;
static unsigned s_stalls, s_stuck[7]; /* for the log */
static struct { u8 *pic; int wide; } s_line[4]; /* given to the chip, by s_queued */
static u8 s_mix_wide[2];
static int s_last_wide, s_ready_wide; /* s_second is s_ready_pic's */
static int s_ready, s_beat = 4, s_blend = 0, s_which = 1, s_swap, s_quit;
static LightEvent s_drawn;
static Thread     s_thread;
static int        s_core;
static unsigned   s_given, s_kept; /* pictures the chip finished; and looked after here */

/* Half of a plus half of b, four bytes at a time. */
static void Mix(u8 *to, const u8 *a, const u8 *b, unsigned bytes)
{
    u32       *d = (u32 *)to;
    const u32 *p = (const u32 *)a, *q = (const u32 *)b;
    for (unsigned n = 0; n < bytes / 4; n += 8) {
        __builtin_prefetch(p + n + 24);
        __builtin_prefetch(q + n + 24);
        for (unsigned k = 0; k < 8; k++) {
            u32 r;
            __asm__("uhadd8 %0, %1, %2" : "=r"(r) : "r"(p[n + k]), "r"(q[n + k]));
            d[n + k] = r;
        }
    }
}

static void Show(u8 *fb, int wide)
{
    s_before = s_shown;
    s_shown = fb;
    s_swap ^= 1;
    /* without bit 6 the top screen shows 800 columns */
    gspPresentBuffer(GFX_TOP, s_swap, fb, fb, ROW_BYTES, GSP_BGR8_OES | (wide ? 0 : BIT(6)) | BIT(8));
}

static void Mixer(void *unused)
{
    (void)unused;
    unsigned done = 0;
    for (;;) {
        while (done == __atomic_load_n(&s_given, __ATOMIC_ACQUIRE) && !__atomic_load_n(&s_quit, __ATOMIC_ACQUIRE))
            LightEvent_Wait(&s_drawn);
        if (__atomic_load_n(&s_quit, __ATOMIC_ACQUIRE)) break;
        done = __atomic_load_n(&s_given, __ATOMIC_ACQUIRE); /* the newest that is finished */
        u8 *pic = s_line[(done - 1) % 4].pic, *mix = NULL;
        const int wide = s_line[(done - 1) % 4].wide;
        /* The chip wrote it behind the processor's back; after this it may be
         * read for this mix and the next. */
        GSPGPU_InvalidateDataCache(pic, BYTES(wide));
        /* and in this core's own cache, which the call above may not reach */
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)pic, BYTES(wide));
        /* A beat of under four refreshes is quick enough as it is. */
        if (__atomic_load_n(&s_blend, __ATOMIC_RELAXED) && s_last != NULL && s_last_wide == wide &&
            __atomic_load_n(&s_beat, __ATOMIC_RELAXED) >= 4) {
            s_which ^= 1;
            mix = s_mix[s_which];
            Mix(mix, s_last, pic, BYTES(wide));
            s_mix_wide[s_which] = (u8)wide;
            svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)mix, BYTES(wide));
            GSPGPU_FlushDataCache(mix, BYTES(wide));
        }
        s_last = pic;
        s_last_wide = wide;
        __atomic_store_n(&s_kept, done, __ATOMIC_RELEASE);
        /* The one before still waits for its refresh: this one after it. */
        for (int looks = 0; __atomic_load_n(&s_ready, __ATOMIC_ACQUIRE) && looks < 500 &&
                            !__atomic_load_n(&s_quit, __ATOMIC_ACQUIRE); looks++)
            svcSleepThread(500000);
        s_ready_mix = mix;
        s_ready_pic = pic;
        s_ready_wide = wide;
        s_ready_no = done;
        __atomic_store_n(&s_ready, 1, __ATOMIC_RELEASE);
    }
}

void PresentInit(void)
{
    for (int i = 0; i < PICS; i++) s_pic[i] = (u8 *)linearAlloc(MAX_BYTES);
    s_mix[0] = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    gfxScreenSwapBuffers(GFX_TOP, false);
    s_mix[1] = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    for (int i = 0; i < PICS; i++) {
        memset(s_pic[i], 0, MAX_BYTES);
        GSPGPU_FlushDataCache(s_pic[i], MAX_BYTES);
    }
    for (int i = 0; i < 2; i++) {
        memset(s_mix[i], 0, MAX_BYTES);
        GSPGPU_FlushDataCache(s_mix[i], MAX_BYTES);
    }
    s_shown = s_mix[0];
    LightEvent_Init(&s_drawn, RESET_ONESHOT);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* A New 3DS has a core the game does not use: mix there if we may. */
    bool n3ds = false;
    APT_CheckNew3DS(&n3ds);
    if (n3ds) s_thread = threadCreate(Mixer, NULL, 8 * 1024, prio - 1, 2, false);
    s_core = s_thread != NULL ? 2 : 0;
    if (s_thread == NULL) s_thread = threadCreate(Mixer, NULL, 8 * 1024, prio - 1, -2, false);
}

int PresentCore(void) { return s_core; }

static unsigned s_screen_wait;
unsigned PresentStalls(unsigned *what) { memcpy(what, s_stuck, sizeof s_stuck); return __atomic_load_n(&s_stalls, __ATOMIC_ACQUIRE); }
unsigned PresentWaited(void) { return __atomic_load_n(&s_screen_wait, __ATOMIC_RELAXED); }

void *PresentTake(int wide)
{
    /* One picture waits for the screen while the chip writes the next.  Until test 53 the
     * chip had to wait for that too: chip, cores and screen stood in one line, and any
     * delay cost a picture. */
    const unsigned most = __atomic_load_n(&s_blend, __ATOMIC_RELAXED) ? 0 : 1;
    const u64 from = svcGetSystemTick(), until = from + SYSCLOCK_ARM11 / 4;
    while ((s32)(s_queued - __atomic_load_n(&s_taken, __ATOMIC_ACQUIRE)) > (s32)most) {
        if (svcGetSystemTick() > until) {
            s_stuck[0] = s_queued; s_stuck[1] = s_taken; s_stuck[2] = s_given; s_stuck[3] = s_kept;
            s_stuck[4] = s_vbl; s_stuck[5] = (unsigned)s_ready | (unsigned)s_beat << 8; s_stuck[6] = s_next_at;
            __atomic_add_fetch(&s_stalls, 1, __ATOMIC_RELEASE);
            __atomic_store_n(&s_taken, s_queued, __ATOMIC_RELEASE); /* no refreshes came: the console slept */
            break;
        }
        svcSleepThread(500000);
    }
    const unsigned waited = (unsigned)((svcGetSystemTick() - from) >> 6);
    __atomic_add_fetch(&s_screen_wait, waited, __ATOMIC_RELAXED);
    if (DrawCoreOn()) DrawCoreIdled(waited);
    u8 *const shown = __atomic_load_n(&s_shown, __ATOMIC_ACQUIRE);
    u8 *const before = s_before, *const second = s_second;
    u8 *const newest = s_target;
    s_target = s_pic[0];
    for (int i = 0; i < PICS; i++) {
        if (s_pic[i] != shown && s_pic[i] != before && s_pic[i] != second && s_pic[i] != newest) {
            s_target = s_pic[i];
            break;
        }
    }
    s_line[s_queued % 4].pic = s_target;
    s_line[s_queued % 4].wide = wide;
    __atomic_store_n(&s_queued, s_queued + 1, __ATOMIC_RELEASE);
    return s_target;
}

void PresentDrawn(void)
{
    if (s_thread == NULL) return;
    /* All that was given to it, by number: a call that got lost would leave a count behind. */
    __atomic_store_n(&s_given, __atomic_load_n(&s_queued, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
    LightEvent_Signal(&s_drawn);
}

const unsigned char *PresentLast(int *columns)
{
    for (int i = 0; i < 40 && __atomic_load_n(&s_kept, __ATOMIC_ACQUIRE) !=
                                  __atomic_load_n(&s_given, __ATOMIC_ACQUIRE); i++)
        svcSleepThread(250000);
    *columns = s_last_wide ? 800 : 400;
    if (s_last != NULL) /* another core may have looked at it: out of this one's cache */
        svcInvalidateProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_last, BYTES(s_last_wide));
    return s_last;
}

void PresentVBlank(void)
{
    s_vbl++;
    if (s_second != NULL) {
        if ((s32)(s_vbl - s_second_at) >= 0) {
            Show(s_second, s_ready_wide);
            s_second = NULL;
        }
        return;
    }
    if (__atomic_load_n(&s_ready, __ATOMIC_ACQUIRE) && (s32)(s_vbl - s_next_at) >= 0) {
        const int beat = __atomic_load_n(&s_beat, __ATOMIC_RELAXED);
        if (s_ready_mix != NULL) {
            Show(s_ready_mix, s_ready_wide);
            s_second = s_ready_pic;
            s_second_at = s_vbl + beat / 2;
        } else {
            Show(s_ready_pic, s_ready_wide);
        }
        s_next_at = s_vbl + beat;
        s_ready = 0;
        /* By its number, not one more: after a stall some may have been given up already. */
        if ((s32)(s_ready_no - __atomic_load_n(&s_taken, __ATOMIC_RELAXED)) > 0)
            __atomic_store_n(&s_taken, s_ready_no, __ATOMIC_RELEASE);
    }
}

void PresentSetBeat(int refreshes) { __atomic_store_n(&s_beat, refreshes, __ATOMIC_RELAXED); }
void PresentSetBlend(int on) { __atomic_store_n(&s_blend, on, __ATOMIC_RELAXED); }

void PresentStop(void)
{
    if (s_thread == NULL) return;
    __atomic_store_n(&s_quit, 1, __ATOMIC_RELEASE);
    LightEvent_Signal(&s_drawn);
    if (R_SUCCEEDED(threadJoin(s_thread, 1000000000ull))) threadFree(s_thread); /* else it still runs */
    s_thread = NULL;
}
