/* 3DS platform code for test 1: log file, clocks, memory, start-up.  AGPL-3.0, like MioPan. */
#include <math.h>
#include "../game/zero_rom/zero2np/src/miopan/miopan_ui/miopan_event_jump.h"
#include <3ds.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <exception>
#include <SDL3/SDL.h>
#include "gfx_3ds.h"
#include "present_3ds.h"
#include "draw_core_3ds.h"

#define DATA_DIR "sdmc:/fatalframe2/"
#ifndef LOG_LINES_PER_SECOND
#define LOG_LINES_PER_SECOND 400
#endif

extern "C" {
u32 __ctru_linear_heap_size = 18u << 20; /* 2 MB of it pays for the picture buffers */
u32 __stacksize__ = 1u << 20;

/* Called by crt0_3ds.s before the library shares memory out: system calls only.
 * A .3dsx has about 75 MB left here and keeps 18 MB for graphics; the .cia runs
 * in the 178 MB mode, where graphics can have 40 MB. */
extern "C" void port_choose_heaps(void)
{
    Handle limit = 0;
    if (R_FAILED(svcGetResourceLimit(&limit, CUR_PROCESS_HANDLE))) return;
    s64 most = 0, used = 0;
    ResourceLimitType what = RESLIMIT_COMMIT;
    if (R_SUCCEEDED(svcGetResourceLimitLimitValues(&most, limit, &what, 1)) &&
        R_SUCCEEDED(svcGetResourceLimitCurrentValues(&used, limit, &what, 1)) &&
        most - used > (s64)(100u << 20))
        __ctru_linear_heap_size = 40u << 20;
    svcCloseHandle(limit);
}

}

/* Sizes the standard C library was built with. A mismatch once crashed the
 * first run on hardware, so fail the build instead. */
static_assert(sizeof(FILE) == 104, "FILE does not match libc.a");
static_assert(sizeof(struct _reent) == 288, "struct _reent does not match libc.a");

static FILE *s_log;
static RecursiveLock s_lock;
static unsigned s_fields; /* 60ths of a second of game time since the meter last looked */
static u64 s_second;
static int s_lines_this_second;
static char s_line[1024];
static int s_line_len;

/* The log is written by a thread of its own, so that no other thread waits for
 * the SD card (one line took about 10 ms, the 10 s summary 0.12 s and more).
 * Put() only queues the line; s_lock guards the queue. */
#define LOG_QUEUE 32768u
static char     s_queue[LOG_QUEUE];
static unsigned s_q_head, s_q_tail; /* bytes, never wrapped */
static unsigned s_q_lost;
static Thread   s_writer;
static LightEvent s_q_work;
static int      s_writer_quit;

/* Writes what is queued.  Only one thread at a time may be in here: the writer,
 * or after it has ended whoever stops the log. */
static void LogWriteQueued(void)
{
    static char out[LOG_QUEUE];
    for (;;) {
        RecursiveLock_Lock(&s_lock);
        unsigned n = s_q_head - s_q_tail;
        for (unsigned i = 0; i < n; i++) out[i] = s_queue[(s_q_tail + i) % LOG_QUEUE];
        s_q_tail = s_q_head;
        const unsigned lost = s_q_lost;
        s_q_lost = 0;
        RecursiveLock_Unlock(&s_lock);
        if (!s_log || (n == 0 && lost == 0)) return;
        fwrite(out, 1, n, s_log);
        if (lost) fprintf(s_log, "[port] %u log lines lost: the queue was full\n", lost);
        fflush(s_log);
    }
}

static void LogWriter(void *unused)
{
    (void)unused;
    while (!__atomic_load_n(&s_writer_quit, __ATOMIC_ACQUIRE)) {
        LightEvent_Wait(&s_q_work);
        LogWriteQueued();
    }
}

static void LogStart(void)
{
    if (!s_log) return;
    LightEvent_Init(&s_q_work, RESET_ONESHOT);
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    /* Ahead of the game, so a line is on its way before the next thing runs;
     * it sleeps while the card works. */
    s_writer = threadCreate(LogWriter, NULL, 16 * 1024, prio - 1, -2, false);
}

/* The end of the log: what is queued goes to the card and the file is closed. */
static void LogStop(void)
{
    if (s_writer) {
        __atomic_store_n(&s_writer_quit, 1, __ATOMIC_RELEASE);
        LightEvent_Signal(&s_q_work);
        threadJoin(s_writer, 2000000000ull);
        threadFree(s_writer);
        s_writer = NULL;
    }
    if (!s_log) return;
    LogWriteQueued();
    fclose(s_log);
    s_log = NULL;
}

/* The caller holds s_lock. */
static void Put(const char *tag, const char *text, int limit)
{
    if (!s_log) return;
    u64 ms = osGetTime();
    static u64 t0; if (!t0) t0 = ms;
    if (ms / 1000 != s_second) { s_second = ms / 1000; s_lines_this_second = 0; }
    if (limit && ++s_lines_this_second > LOG_LINES_PER_SECOND) return;
    static char line[1100];
    int n = snprintf(line, sizeof line, "%7.2f %s%s\n", (ms - t0) / 1000.0, tag, text);
    if (n <= 0) return;
    if (n >= (int)sizeof line) n = sizeof line - 1;
    if (!s_writer) { /* before it starts, or if it could not: as before */
        fwrite(line, 1, n, s_log);
        fflush(s_log);
        return;
    }
    if (LOG_QUEUE - (s_q_head - s_q_tail) < (unsigned)n) { s_q_lost++; return; }
    for (int i = 0; i < n; i++) s_queue[(s_q_head + i) % LOG_QUEUE] = line[i];
    s_q_head += n;
    LightEvent_Signal(&s_q_work);
}

static bool PanelUp(void);

/* Our own lines: always written and flushed; shown on the bottom screen until the meter is up. */
void VitaLog(const char *fmt, ...)
{
    char text[512];
    va_list ap; va_start(ap, fmt); vsnprintf(text, sizeof text, fmt, ap); va_end(ap);
    RecursiveLock_Lock(&s_lock);
    Put("[port] ", text, 0);
    if (!PanelUp()) {
        printf("%.39s\n", text);
        gfxFlushBuffers(); gfxScreenSwapBuffers(GFX_BOTTOM, false);
    }
    RecursiveLock_Unlock(&s_lock);
}

void VitaLogMemory(const char *tag)
{
    struct mallinfo mi = mallinfo();
    VitaLog("mem %s: used %u KB, heap %u KB", tag, (unsigned)mi.uordblks / 1024u,
            (unsigned)(envGetHeapSize() ? envGetHeapSize() : (u32)mi.arena) / 1024u);
    VitaLog("  free: app %u KB, linear %u KB", (unsigned)(osGetMemRegionFree(MEMREGION_APPLICATION) / 1024),
            (unsigned)(linearSpaceFree() / 1024));
}

/* ---- the bottom screen while playing --------------------------------------- */
extern "C" int PortSoundState(void);
static bool s_panel_soon;
static bool s_panel_up; /* from then on our lines go to the log only */
static bool PanelUp(void) { return s_panel_up; }
static int  s_bright;
static int  s_blend = 0;
extern "C" int port_draw_all; /* gra3dBoundingBox.c */
/* The SAVE button: asked for by a finger, answered inside the game's frame. */
extern "C" const char *PortSaveHere(void); /* map_3ds.cpp */
static bool        s_save_asked;
static const char *s_save_note = "";
static int         s_save_note_left; /* seconds it stays */
/* The TITLE and QUIT buttons, beside the number: the first tap asks, a second does it. */
extern "C" const char *PortTitleBlocked(void); /* map_3ds.cpp */
static int  s_leave_asked; /* 1 title, 2 quit */
static u64  s_leave_until;
static bool s_quit_asked;
static bool s_title_asked;
static u64  s_title_until;
static void DrawLeaveButtons(void)
{
    const int asked = s_leave_asked != 0 && osGetTime() < s_leave_until ? s_leave_asked : 0;
    for (int y = 0; y < 3; y++) {
        printf("\x1b[%d;33H\x1b[7m%s\x1b[0m", 5 + y, y != 1 ? "       " : asked == 1 ? " SURE? " : " TITLE ");
        printf("\x1b[%d;33H\x1b[7m%s\x1b[0m", 10 + y, y != 1 ? "       " : asked == 2 ? " SURE? " : " QUIT  ");
    }
}
static void LeaveTap(int which)
{
    const u64 now = osGetTime();
    s_panel_soon = true;
    if (s_leave_asked == which && now < s_leave_until) {
        s_leave_asked = 0;
        s_save_note = which == 1 ? "Going to the title..." : "Closing...";
        s_save_note_left = 3;
        if (which == 2) { s_quit_asked = true; return; }
        s_title_asked = true;
        s_title_until = now + 10000;
        return;
    }
    if (which == 1) {
        if (const char *why = PortTitleBlocked()) {
            s_save_note = why;
            s_save_note_left = 4;
            return;
        }
    }
    s_leave_asked = which;
    s_leave_until = now + 5000;
    s_save_note = "Unsaved progress is lost. Tap again.";
    s_save_note_left = 5;
}
/* main/main.c, once a step where the game looks for its own reset buttons. */
extern "C" int PortTitleAsked(int locked)
{
    if (!s_title_asked) return 0;
    if (locked) {
        if (osGetTime() > s_title_until) {
            s_title_asked = false;
            s_save_note = "Not possible just now: try again.";
            s_save_note_left = 4;
        }
        return 0;
    }
    s_title_asked = false;
    VitaLog("title button: back to the title");
    return 1;
}
static const char *s_note; /* in place of the brightness line */
static int  s_wide = 2; /* 0 off, 1 on, 2 by itself; not saved */
static bool s_narrow;   /* what AUTO has settled on */
static bool WideNow(void) { return s_wide == 1 || (s_wide == 2 && !s_narrow); }
static int  s_sharp = 2;
/* The other language's voices (io/miopan_undub.cpp). */
extern "C" int  MioPan_UndubAvailable(void);
extern "C" int  MioPan_UndubGetEnabled(void);
extern "C" void MioPan_UndubSetEnabled(int enable);
#define VOICES_FILE DATA_DIR "voices.txt"
static int  s_core_on = 1;
int         port_remake_textures;

extern "C" int  MioPan_InputGetGyroLook(void);
extern "C" void MioPan_InputSetGyroLook(int enable);

static void PrintControls(void)
{
    static const char *const kLines[] = {
        "Circle pad / D-pad   walk",
        "Y (hold)             run",
        "B        confirm, take photo",
        "A        raise / lower camera",
        "X        menu, close map",
        "SELECT   map      START  pause",
        "L, R, ZL, ZR, C-stick  as on PS2",
        "START+SELECT         quit",
        "Hold the number: save this picture",
        "Tap below: right brighter, left darker",
        "Camera raised: drag here to aim",
    };
    for (const char *line : kLines) printf("%s\n", line);
}

/* ---- the floor map on the bottom screen (port/map_3ds.cpp) ------------------ */
extern "C" void PortMapWork(void);
extern "C" void PortMapTick(int again);
static int        s_map_wanted = 1; /* a tap goes between the map and the settings */
static int        s_map_there;      /* the game has a map for this place */
static bool       s_map_up, s_map_again;
static LightEvent s_map_event;
static LightLock  s_map_lock = 1;
static Thread     s_map_thread;
static volatile bool s_map_stop;

static void MapWorker(void *)
{
    while (true) {
        LightEvent_Wait(&s_map_event);
        if (s_map_stop) return;
        PortMapWork();
    }
}
extern "C" void PortMapSignal(void)
{
    static bool tried;
    if (!tried) {
        tried = true;
        LightEvent_Init(&s_map_event, RESET_ONESHOT);
        /* Below everything: it runs while the game waits for the drawing core. */
        s_map_thread = threadCreate(MapWorker, NULL, 32 * 1024, 0x3F, 0, false);
        if (!s_map_thread) VitaLog("map: no thread");
    }
    if (s_map_thread) LightEvent_Signal(&s_map_event);
}
static void MapStop(void)
{
    if (!s_map_thread) return;
    s_map_stop = true;
    LightEvent_Signal(&s_map_event);
    threadJoin(s_map_thread, 2000000000ull);
    threadFree(s_map_thread);
    s_map_thread = NULL;
}
extern "C" void PortMapLock(int lock) { lock ? LightLock_Lock(&s_map_lock) : LightLock_Unlock(&s_map_lock); }
extern "C" void PortMapAvailable(int there) { s_map_there = there; }
extern "C" unsigned short *PortBottomBegin(void)
{
    RecursiveLock_Lock(&s_lock);
    return s_map_up ? (unsigned short *)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL) : NULL;
}
extern "C" void PortBottomEnd(void)
{
    if (s_map_up) GSPGPU_FlushDataCache(gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL), 320 * 240 * 2);
    RecursiveLock_Unlock(&s_lock);
}
extern "C" void PortMapFrame(void) /* once a drawn picture, on the game's thread */
{
    const bool up = s_map_wanted && s_map_there && s_panel_up;
    if (up != s_map_up) {
        RecursiveLock_Lock(&s_lock);
        s_map_up = up;
        s_map_again = up;
        if (up) {
            consoleClear();
            printf("\x1b[30;1HTap for the settings\x1b[30;30H>>SAVE<<");
        } else {
            s_panel_up = false; /* drawn anew at the next count */
            s_panel_soon = true;
        }
        RecursiveLock_Unlock(&s_lock);
    }
    const bool again = s_map_again;
    s_map_again = false;
    PortMapTick(again);
}

/* Figures three wide and five tall, each cell two characters square. */
static char s_shown[10][41];
static void BigNumber(const char *text, int row)
{
    static const unsigned char kRows[11][5] = {
        {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
        {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
        {0, 0, 0, 0, 2}, /* the point */
    };
    for (int y = 0; y < 10; y++) {
        char line[41];
        int  n = 0;
        for (const char *c = text; *c != 0 && n + 8 < 40; c++) {
            const int glyph = *c == '.' ? 10 : *c - '0';
            for (int x = 0; x < 3; x++) {
                if (glyph == 10 && x != 1) continue;
                const char fill = (kRows[glyph][y / 2] >> (2 - x)) & 1 ? (char)0xDB : ' ';
                line[n++] = fill;
                line[n++] = fill;
            }
            line[n++] = ' ';
            line[n++] = ' ';
        }
        while (n < 40) line[n++] = ' ';
        line[n] = 0;
        /* Only what changed: drawing text costs the game's own processor time. */
        int first = 0, last = 38;
        while (first <= last && line[first] == s_shown[y][first]) first++;
        while (last >= first && line[last] == s_shown[y][last]) last--;
        if (first <= last) printf("\x1b[%d;%dH%.*s", row + y, first + 1, last - first + 1, line + first);
        memcpy(s_shown[y], line, sizeof s_shown[y]);
    }
}

/* Once a step, drawn or not: every second the two numbers are worked out anew. */
void PortMeterTick(bool drawn)
{
    static u64 from;
    static unsigned pictures;
    static float chip;
    const u64 now = svcGetSystemTick();
    if (!from) { from = now; s_fields = 0; return; }
    pictures += drawn;
    if (drawn) chip += GfxLastChipMs();
    const double secs = (double)(now - from) / SYSCLOCK_ARM11;
    if (secs < 1.0 && !(s_panel_soon && secs > 0.1)) return;
    s_panel_soon = false;
    char number[16];
    snprintf(number, sizeof number, "%.1f", pictures / secs);
    const int speed = (int)(s_fields * 100.0 / (60.0 * secs) + 0.5);
    RecursiveLock_Lock(&s_lock);
    if (s_map_up) {
        printf("\x1b[29;1H%s a second   chip %d ms   \x1b[30;1H%-40.40s", number,
               pictures ? (int)(chip / pictures + 0.5f) : 0, "");
        printf("\x1b[30;1H%s", s_save_note_left > 0 ? s_save_note : "Tap for the settings");
        if (s_save_note_left > 0) s_save_note_left--;
        else printf("\x1b[30;30H>>SAVE<<");
        gfxFlushBuffers();
        RecursiveLock_Unlock(&s_lock);
        goto counted;
    }
    if (!s_panel_up) { memset(s_shown, 0, sizeof s_shown); consoleClear(); s_panel_up = true; printf("\x1b[17;1H"); PrintControls(); }
    printf("\x1b[1;1H%s\x1b[2;1HPICTURES A SECOND (PS2 game: 30)",
           s_map_there ? ">>TAP HERE: FLOOR MAP<<" : "                       ");
    printf("\x1b[1;30H>>SAVE<<");
    BigNumber(number, 4);
    DrawLeaveButtons();
    printf("\x1b[15;1HGame speed: %3d%% of normal   ", speed > 100 ? 100 : speed);
    printf("\x1b[16;1H>>TAP: WIDE %s<<  >>TAP: SHARP %s<< ", s_wide == 2 ? "AUTO" : s_wide ? "ON  " : "OFF ",
           !GfxCanSharp() ? "-- " : s_sharp == 2 ? "MAX" : s_sharp ? "ON " : "OFF");
    printf("\x1b[28;1HChip %3d ms   Sound %s", pictures ? (int)(chip / pictures + 0.5f) : 0,
           PortSoundState() ? "ON " : "off: no dspfirm.cdc");
    static char note[40];
    /* Two files: the picture as it is, then with nothing left out as off the
     * screen, to tell a shape skipped by mistake from one drawn wrong. */
    static int first, wait;
    if (wait > 0 && --wait == 0) GfxSavePicture();
    if (const int saved = GfxSavedPicture()) {
        const bool more = saved > 0 && first == 0;
        if (more) {
            first = saved;
            port_draw_all = 1;
            wait = 3;
        } else {
            if (saved > 0) snprintf(note, sizeof note, "Saved: picture%d.bin and picture%d.bin", first, saved);
            s_note = saved > 0 ? note : "Not saved: is the card full?";
            first = port_draw_all = 0;
        }
    }
    if (s_save_note_left > 0) {
        s_save_note_left--;
        printf("\x1b[29;1H%-39.39s", s_save_note);
    } else if (s_note != nullptr) printf("\x1b[29;1H%-39.39s", s_note);
    else printf("\x1b[29;1HBrightness %d of 4 %-20s", s_bright, "");
    printf("\x1b[30;1H>>MOTION AIM: %s<<", MioPan_InputGetGyroLook() ? "ON " : "OFF");
    if (MioPan_UndubAvailable())
        printf(" >>VOICES: %s<<", MioPan_UndubGetEnabled() ? "JAPANESE" : "ENGLISH ");
    gfxFlushBuffers(); gfxScreenSwapBuffers(GFX_BOTTOM, false);
    RecursiveLock_Unlock(&s_lock);
counted:
    static unsigned ticks;
    if (++ticks % 10 == 0) {
        unsigned n[3];
        GfxTexCounts(n);
        VitaLog("textures: %u opaque, %u with holes, %u see-through; mixing on core %d", n[0], n[1], n[2], PresentCore());
    }
    from = now; pictures = 0; s_fields = 0; chip = 0;
}

/* ---- keeping the game's pace -----------------------------------------------
 * The game moves one step each time it goes round its loop.  A picture is drawn
 * every s_every steps (1 to 3), the same for as long as the scene stays as
 * heavy, so that each picture can stay on the screen equally long; the steps in
 * between are only thought. */
extern "C" { int port_skip_draw; unsigned int port_step; }
extern int PortPhotoTaking(void); /* ingame.c */
static int s_every = 1, s_position, s_beat_changes;
int PortBeatChanges(void) { const int n = s_beat_changes; s_beat_changes = 0; return n; }

void PortFrameBegins(void)
{
    port_step++;
    if (s_position >= s_every) s_position = 0;
    /* The game photographs the step it is in, so the first ones are all drawn. */
    static int photo_steps;
    photo_steps = PortPhotoTaking() ? photo_steps + 1 : 0;
    if (photo_steps > 0 && photo_steps < 6) s_position = 0;
    port_skip_draw = s_position != 0;
    s_position++;
}

/* AUTO width.  The 800-wide picture is twice the dots for the graphics chip.  Go
 * to 400 only where that buys a quicker rhythm, and back when it no longer does. */
static void ChooseWidth(float step, float drawn, float thought, float chip)
{
    static int for_narrow, for_wide, since = 1000, wait = 45;
    since++;
    if (s_wide != 2 || since < 12)
    {
        return; /* the last change is still on its way through */
    }
    const auto beats = [&](float ms) {
        int n = 1;
        while (n < 3 && (drawn + (n - 1) * thought > n * step * 0.94f || ms + 2.0f > n * step)) n++;
        return n;
    };
    const int now = beats(chip), other = beats(s_narrow ? chip * 1.7f : chip * 0.62f);
    if (!s_narrow)
    {
        for_narrow = other < now ? for_narrow + 1 : 0;
        if (for_narrow < 8) return;
        /* Wide did not last: look longer before the next try. */
        wait = since < 150 ? (wait < 600 ? wait * 2 : 1200) : 45;
    }
    else
    {
        for_wide = other <= now ? for_wide + 1 : 0;
        if (for_wide < wait) return;
    }
    s_narrow = !s_narrow;
    for_narrow = for_wide = since = 0;
    GfxSetWide(!s_narrow);
    VitaLog("wide picture by itself: %s (chip %.1f ms, step %.1f, drawn %.1f)", s_narrow ? "off" : "on",
            chip, thought, drawn);
}

/* Called after every step with the processor time it took. */
static void ChooseBeat(float ms, int fields)
{
    static float drawn = 30.0f, thought = 10.0f;
    static int up, down, odd;
    const float step = 1000.0f * fields / 59.83f;

    /* Waiting for the screen to take the last picture is time to spare, not work:
     * the slower the rhythm, the longer it is, and it must not hold it there. */
    static uint32_t waited, screen;
    const uint32_t w = DrawCoreWaited() - waited, p = PresentWaited() - screen;
    waited += w; screen += p;
    ms -= (float)((w < p ? w : p) * 64.0 * 1000.0 / SYSCLOCK_ARM11);

    if (ms > 500.0f) return; /* loading */
    if (port_skip_draw) {
        thought += (ms - thought) * 0.2f;
        return;
    }
    /* One slow picture (a file read, a new texture) says nothing about the scene:
     * believe it only when the next ones are slow too. */
    if (ms > drawn * 1.4f && ++odd < 3) return;
    if (ms <= drawn * 1.4f) odd = 0;
    drawn += (ms - drawn) * 0.3f;

    float chip = GfxLastChipMs();
#ifdef WIDTH_TEST
    chip = WideNow() ? 38.0f : 22.0f;
#endif
    ChooseWidth(step, drawn, thought, chip);
    int want = 1;
    /* Going faster asks for a little room to spare, or it would not last. */
    while (want < 3 && (drawn + (want - 1) * thought > want * step * (want < s_every ? 0.94f : 0.98f) ||
                        chip + 2.0f > want * step)) want++;
    static int patience = 6, held;
    held++;
    if (want > s_every) {
        down = 0;
        if (++up >= 3) {
            /* A quicker rhythm that did not last: wait longer before the next try. */
            patience = held < 60 ? (patience < 24 ? patience * 2 : 48) : 6;
            s_every = want; up = held = 0; s_beat_changes++;
        }
    } else if (want < s_every) {
        up = 0;
        if (++down >= patience) { s_every = want; down = held = 0; s_beat_changes++; }
    } else {
        up = down = 0;
    }
    PresentSetBeat(s_every * fields);
}

/* ---- buttons and sticks ----------------------------------------------------
 * Read straight from the console, in PlayStation positions.  The game looks
 * once per picture, and pictures are far apart here, so a second thread
 * remembers taps made in between. */
static u32           s_taps, s_pad;
static Thread        s_tap_thread;
static volatile bool s_tap_stop;

static u32 RawButtons(void)
{
    u32 id = hidSharedMem[4];
    return hidSharedMem[10 + (id > 7 ? 7 : id) * 4];
}

static void TapWatch(void *)
{
    u32 before = RawButtons();
    while (!s_tap_stop) {
        const u32 now = RawButtons();
        __atomic_fetch_or(&s_taps, now & ~before, __ATOMIC_RELAXED);
        before = now;
        svcSleepThread(8000000);
    }
}

static void TapWatchStart(void)
{
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_tap_thread = threadCreate(TapWatch, NULL, 4096, prio - 1, -2, false);
    if (!s_tap_thread) VitaLog("tap watcher not started");
}

static void TapWatchStop(void)
{
    if (!s_tap_thread) return;
    s_tap_stop = true;
    threadJoin(s_tap_thread, U64_MAX);
    threadFree(s_tap_thread);
    s_tap_thread = NULL;
}

/* In the game's order: up down left right, triangle cross square circle,
 * L1 L2 R1 R2, START SELECT, L3 R3. */
static const u32 kPadKey[16] = { KEY_DUP, KEY_DDOWN, KEY_DLEFT, KEY_DRIGHT, KEY_X, KEY_B, KEY_Y, KEY_A,
                                 KEY_L, KEY_ZL, KEY_R, KEY_ZR, KEY_START, KEY_SELECT, 0, 0 };

extern "C" int __wrap_MioPan_InputButtonHeld(int i)
{
    /* The game asks for button 0 first: take one picture of the pad there. */
    if (i == 0) s_pad = hidKeysHeld() | RawButtons() | __atomic_exchange_n(&s_taps, 0, __ATOMIC_RELAXED);
    return i >= 0 && i < 16 && (s_pad & kPadKey[i]) != 0;
}

/* 0 LX, 1 LY, 2 RX, 3 RY; 127 is centre, up and left are low. */
extern "C" unsigned char PortStickValue(int i)
{
    circlePosition c;
    if (i < 2) hidCircleRead(&c); else hidCstickRead(&c);
    if (c.dx * c.dx + c.dy * c.dy < 20 * 20) return 127;
    static u8 said[2];
    if (said[i / 2] == 0) { /* once each, for the log */
        said[i / 2] = 1;
        VitaLog("%s used: %d,%d", i < 2 ? "circle pad" : "C-stick", c.dx, c.dy);
    }
    const int push = (i & 1) ? -c.dy : c.dx;
    const int value = 127 + push * 128 / 140; /* a full push before the pad's stop */
    return (unsigned char)(value < 0 ? 0 : value > 255 ? 255 : value);
}

static void Fatal(const char *why)
{
    s_panel_up = false;
    consoleClear();
    VitaLog("STOPPED: %s", why);
    VitaLog("Press START to exit.");
    LogStop();
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gspWaitForVBlank();
    }
    _Exit(1);
}

extern "C" void PortStop(const char *why) { Fatal(why); }

/* How much the game scene is brightened: level 1 is as drawn.  The 3DS screen
 * loses the PS2's darkest shades, so the top level is the default. */
static const float kBright[4] = {1.0f, 1.25f, 2.0f, 3.0f};
#define BRIGHT_FILE DATA_DIR "brightness.txt"

static void LoadBrightness(void)
{
    FILE *f = fopen(BRIGHT_FILE, "r");
    int   level;
    if (!f) return;
    if (fscanf(f, "%d", &level) == 1 && level >= 1 && level <= 4) s_bright = level;
    fclose(f);
}

/* The sound chip needs its program, which only the console itself can give:
 * dspfirm.cdc, that the DSP1 app copies out.  Without it, silence at the right
 * pace.  With audio_to_file.txt beside the log the sound goes to a file. */
static int s_sound; /* 0 none, 1 plays, 2 to a file */
static void ChooseSound(void)
{
    struct stat st;
    if (stat(DATA_DIR "audio_to_file.txt", &st) == 0) {
        s_sound = 2;
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk");
        SDL_SetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, DATA_DIR "audio.raw");
    } else if (stat("sdmc:/3ds/dspfirm.cdc", &st) == 0) {
        s_sound = 1;
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "n3ds,dummy");
    } else {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    }
    VitaLog("sound: %s", s_sound == 2 ? "to a file" : s_sound ? "dspfirm.cdc found"
                         : "none, sdmc:/3ds/dspfirm.cdc is missing (the DSP1 app makes it)");
}

/* A tap on the big number turns blending on and off (held a second); below it, the right half
 * of the bottom screen is brighter, the left darker. */
struct VitaMotionSample { uint64_t ns; float w[3]; }; /* as in vita_port.h */
/* ---- aiming the Camera Obscura by turning the console, or with a finger ---- */

extern "C" int PortFinderUp(void); /* miopan_input.cpp */
#define AIM_FILE DATA_DIR "motion_aim.txt"

static float s_drag_dx, s_drag_dy;

void VitaTouchDragTake(float *dx, float *dy)
{
    *dx = s_drag_dx;
    *dy = s_drag_dy;
    s_drag_dx = s_drag_dy = 0;
}

/* The readings since the last call, in radians a second around the console's
 * right, up and towards-the-player axes.  The system keeps the latest 32, about
 * a third of a second.  Its own axes: left, out of the touch screen, away. */
int VitaMotionRead(VitaMotionSample *out, int max)
{
    static bool  started, working;
    static float scale;
    static u32   last;
    static u64   last_ms, clock_ns;
    if (!started) {
        started = true;
        float per_degree = 0;
        const Result on = HIDUSER_EnableGyroscope();
        working = R_SUCCEEDED(on) &&
                  R_SUCCEEDED(HIDUSER_GetGyroscopeRawToDpsCoefficient(&per_degree)) && per_degree > 0;
        scale = working ? 3.14159265f / 180.0f / per_degree : 0;
        VitaLog("motion sensor %s, %d raw to 100 degrees a second", working ? "on" : "not there",
                (int)(per_degree * 100));
        if (working) last = hidSharedMem[86 + 4];
        last_ms = osGetTime();
        return 0;
    }
    if (!working) return 0;
    const u32 newest = hidSharedMem[86 + 4];
    if (newest > 31) return 0;
    int n = (int)((newest - last) & 31);
    if (n > max) n = max;
    const u64 now = osGetTime();
    if (n == 0) return 0;
    u64 each = (now - last_ms) * 1000000ull / (unsigned)n;
    if (each > 20000000ull) each = 10000000ull;
    for (int i = 0; i < n; i++) {
        const angularRate w = ((const angularRate *)&hidSharedMem[86 + 8])[(newest - n + 1 + i) & 31];
        clock_ns += each;
        out[i].ns = clock_ns;
        out[i].w[0] = -w.x * scale;
        out[i].w[1] = w.z * scale; /* libctru names the second and third the other way round */
        out[i].w[2] = -w.y * scale;
    }
    last = newest;
    last_ms = now;
    return n;
}

static void TouchBrightness(void)
{
    static bool was;
    static u64  since; /* a finger resting on the number; 0 when not */
    static touchPosition drag;
    const bool now = (hidKeysHeld() & KEY_TOUCH) != 0;
    if (PortFinderUp()) {
        /* The whole touch screen aims; nothing on it can be pressed by accident. */
        touchPosition at;
        hidTouchRead(&at);
        if (now && was && since == 0) {
            const float k = 1456.0f / 320.0f; /* across the screen as across the Vita's picture */
            s_drag_dx += ((int)at.px - (int)drag.px) * k;
            s_drag_dy += ((int)at.py - (int)drag.py) * k;
        }
        drag = at;
        since = 0;
        was = now;
        return;
    }
    s_drag_dx = s_drag_dy = 0;
    if (!now) {
        since = 0;
    } else if (since != 0 && osGetTime() - since > 1000) {
        since = 0;
        GfxSavePicture();
        s_note = "Saving the picture, wait...";
    }
    if (now && !was) {
        touchPosition at;
        hidTouchRead(&at);
        if (at.px >= 220 && (s_map_up ? at.py >= 216 : at.py < 20)) {
            s_save_asked = true;
            was = now;
            return;
        }
        if (s_map_up || (at.py < 24 && s_map_there)) {
            s_map_wanted = !s_map_wanted;
            VitaLog("bottom screen: %s", s_map_wanted ? "map" : "settings");
            was = now;
            return;
        }
        if (at.py >= 205 && at.px >= 156 && MioPan_UndubAvailable()) {
            const int japanese = !MioPan_UndubGetEnabled();
            MioPan_UndubSetEnabled(japanese);
            FILE *f = fopen(VOICES_FILE, "w");
            if (f) { fprintf(f, "%s\n", japanese ? "japanese" : "english"); fclose(f); }
            VitaLog("voices: %s, from the next line spoken", japanese ? "Japanese" : "English");
            was = now;
            return;
        }
        if (at.py >= 205) {
            const int aim = !MioPan_InputGetGyroLook();
            MioPan_InputSetGyroLook(aim);
            FILE *f = fopen(AIM_FILE, "w");
            if (f) { fprintf(f, "%s\n", aim ? "on" : "off"); fclose(f); }
            VitaLog("motion aiming %s", aim ? "on" : "off");
            was = now;
            return;
        }
        if (at.py >= 112 && at.py < 136 && at.px >= 160) {
            if (GfxCanSharp()) {
                s_sharp = (s_sharp + 1) % 3;
                GfxSetSharp(s_sharp);
                VitaLog("sharp textures %s", s_sharp == 2 ? "max" : s_sharp ? "on" : "off");
            }
            was = now;
            return;
        }
        if (at.py >= 112 && at.py < 136) {
            s_wide = s_wide == 2 ? 1 : s_wide == 1 ? 0 : 2; /* auto, on, off */
            GfxSetWide(WideNow());
            VitaLog("wide picture %s", s_wide == 2 ? "auto" : s_wide ? "on" : "off");
            was = now;
            return;
        }
        if (at.px >= 252 && at.py >= 24 && at.py < 112) {
            LeaveTap(at.py < 66 ? 1 : 2);
            was = now;
            return;
        }
        if (at.py < 112) {
            since = osGetTime(); /* a second's hold, so no stray tap does it */
            was = now;
            return;
        }
        const int level = s_bright + (at.px >= 160 ? 1 : -1);
        if (level >= 1 && level <= 4) {
            s_bright = level;
            s_note = nullptr;
            FILE *f = fopen(BRIGHT_FILE, "w");
            if (f) { fprintf(f, "%d\n", level); fclose(f); }
        }
        VitaLog("brightness %d of 4", s_bright);
    }
    was = now;
}

/* graphics/effect/effect_scr.c, once the scene is drawn and before the HUD */
/* Lights and flames are laid over the scene before it is brightened: they are
 * drawn that much weaker, or every flame would be a white blot. */
extern "C" float PortGlowScale(void) { return 1.0f / kBright[s_bright - 1]; }
/* A developed photo is twice the scene on the PS2.  From our third setting on the
 * scene is lifted that far already: a little more is enough, and does not go pale. */
extern "C" float PortPhotoScale(void)
{
    const float gain = kBright[s_bright - 1];
    return gain < 1.5f ? 1.0f / gain : 0.7f;
}
/* Light on what no lamp reaches, of 128 for a texture as it is (renderer_3ds.cpp). */
extern "C" float PortFillLight(void)
{
    static const float fill[4] = {0.0f, 0.0f, 4.0f, 7.0f};
    return fill[s_bright - 1];
}
extern "C" void PortBrightenScene(void) { GfxBrighten(kBright[s_bright - 1]); }

extern void PortCardCheck(void); /* port/cardcheck_3ds.cpp */

/* Stock newlib's heap lock does nothing, and the game has threads. */
static RecursiveLock s_heap = { 1, 0, 0 };
extern "C" void __malloc_lock(struct _reent *) { RecursiveLock_Lock(&s_heap); }
extern "C" void __malloc_unlock(struct _reent *) { RecursiveLock_Unlock(&s_heap); }

/* SDL's own messages belong in the log too: they say which disc layout was
 * picked and what was not found. */
static void SdlLog(void *, int, SDL_LogPriority, const char *message)
{
    RecursiveLock_Lock(&s_lock);
    Put("[sdl] ", message, 1);
    RecursiveLock_Unlock(&s_lock);
}

/* sdk/iop_host.cpp and sdk/iop_voice.cpp */
extern "C" void MioPan_VoiceShutdown(void);
extern "C" void PortMovieStop(void); /* movie_vita.cpp */
extern "C" void MioPan_IopHostShutdown(void);
extern "C" int  MioPan_VblankShutdown(void); /* sdk/libgraph.cpp */

/* Only a question for the log: will this console run a thread of ours on its
 * fourth core? Nothing is moved there yet. */
static volatile int s_fourth_ran = -1;
static bool s_fourth; /* there is a fourth core to use */
static void FourthProbe(void *) { s_fourth_ran = (int)svcGetProcessorID(); }
static void AskForFourthCore(void)
{
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    Thread t = threadCreate(FourthProbe, NULL, 4096, prio, 3, false);
    if (t == NULL) { VitaLog("fourth core: refused"); return; }
    if (R_FAILED(threadJoin(t, 500ull * 1000 * 1000)) || s_fourth_ran < 0) {
        VitaLog("fourth core: the thread did not run");
        threadDetach(t);
        return;
    }
    VitaLog("fourth core: a thread ran on core %d", s_fourth_ran);
    threadFree(t);
    s_fourth = true;
}

static void Terminate() { Fatal("unhandled C++ error (std::terminate)"); }

extern "C" {

void MioPan_LogInit(void)
{
    if (s_log) return;
    RecursiveLock_Init(&s_lock);
    gfxInitDefault();
    consoleInit(GFX_BOTTOM, NULL); /* the picture has the top screen */
    mkdir(DATA_DIR, 0777);
    s_log = fopen(DATA_DIR "log.txt", "w");
    LogStart();
    std::set_terminate(Terminate);
    bool n3ds = false; APT_CheckNew3DS(&n3ds);
    osSetSpeedupEnable(true);
    VitaLog("Fatal Frame II 3DS, test 36 (title and quit buttons)");
    VitaLog("built %s %s, %s", __DATE__, __TIME__, n3ds ? "New 3DS" : "OLD 3DS");
    VitaLog("log: %s", s_log ? "sdmc:/fatalframe2/log.txt" : "FAILED TO OPEN");
    VitaLogMemory("boot");
    VitaLog("started from: %s", envIsHomebrew() ? "a .3dsx" : "the HOME menu (.cia)");
    if (n3ds) AskForFourthCore();
    void *probe = malloc(33 * 1024 * 1024);
    if (!probe) Fatal("not enough memory for the game. Send log.txt.");
    free(probe);
    SDL_SetLogOutputFunction(SdlLog, NULL);
    SDL_setenv_unsafe("MIOPAN_DATA_DIR", DATA_DIR, 1);
    ChooseSound();
    /* SDL otherwise looks up every handle it is given, under a lock, on every call. */
    SDL_SetHint(SDL_HINT_INVALID_PARAM_CHECKS, "1");
    if (!SDL_Init(SDL_INIT_EVENTS | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO))
        VitaLog("SDL_Init failed: %s", SDL_GetError());
    VitaLog("SDL ready");
    s_bright = 4;
    GfxSetWide(WideNow());
    LoadBrightness();
    VitaLog("brightness %d of 4", s_bright);
    printf("\n");
    PrintControls();
    gfxFlushBuffers(); gfxScreenSwapBuffers(GFX_BOTTOM, false);
    TapWatchStart();
}

int PortSoundState(void) { return s_sound; }
const char *MioPan_LogPath(void) { return DATA_DIR "log.txt"; }
void MioPan_LogFlush(void) { if (s_writer) LightEvent_Signal(&s_q_work); else if (s_log) fflush(s_log); }

/* The game's own printf lines: log only, at most 40 a second. */
int MioPan_LogVPrintf(const char *fmt, va_list ap)
{
    char text[512];
    /* Formatting is inside the lock too: all threads share the library's one
     * scratch area for decimal numbers. */
    RecursiveLock_Lock(&s_lock);
    int n = vsnprintf(text, sizeof text, fmt, ap);
    if (n <= 0) { RecursiveLock_Unlock(&s_lock); return n; }
    int len = n < (int)sizeof text - 1 ? n : (int)sizeof text - 1;
    for (int i = 0; i < len; i++) {
        if (text[i] != '\n') s_line[s_line_len++] = text[i];
        if (text[i] == '\n' || s_line_len == (int)sizeof s_line - 1) {
            if (s_line_len) { s_line[s_line_len] = 0; Put("", s_line, 1); }
            s_line_len = 0;
        }
    }
    RecursiveLock_Unlock(&s_lock);
    return n;
}

int MioPan_LogPrintf(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = MioPan_LogVPrintf(fmt, ap);
    va_end(ap);
    return n;
}

extern "C" {
int sceMcInit(void);
int sceMcSync(int, int *, int *);
int sceMcGetInfo(int, int, int *, int *, int *);
int sceMcGetDir(int, int, const char *, unsigned, int, void *);
int sceMcOpen(int, int, const char *, int);
int sceMcClose(int);
int sceMcRead(int, void *, int);
int sceMcWrite(int, const void *, int);
int sceMcMkdir(int, int, const char *);
int sceMcDelete(int, int, const char *);
}
/* jump.txt "mc": one round trip through the card, each answer in the log. */
static int McWait(void) { int c = 0, r = -999; sceMcSync(0, &c, &r); return r; }
static void McTest(void)
{
    static char out[70000], in[70000];
    static unsigned long long table[64 * 4];
    for (unsigned i = 0; i < sizeof out; i++) out[i] = (char)(i * 7 + 3);
    sceMcGetInfo(0, 0, NULL, NULL, NULL); VitaLog("mc info %d", McWait());
    sceMcMkdir(0, 0, "TESTDIR"); VitaLog("mc mkdir %d", McWait());
    sceMcOpen(0, 0, "/TESTDIR/ONE", 0x202 | 1); const int fd = McWait(); VitaLog("mc create %d", fd);
    sceMcWrite(fd, out, sizeof out); VitaLog("mc write %d", McWait());
    sceMcClose(fd); McWait();
    sceMcGetDir(0, 0, "TESTDIR/*", 0, 16, table); VitaLog("mc list %d", McWait());
    sceMcOpen(0, 0, "/TESTDIR/ONE", 1); const int rd = McWait(); VitaLog("mc open %d", rd);
    sceMcRead(rd, in, sizeof in); VitaLog("mc read %d, same %d", McWait(), memcmp(in, out, sizeof in) == 0);
    sceMcClose(rd); McWait();
    sceMcDelete(0, 0, "/TESTDIR/ONE"); VitaLog("mc delete %d", McWait());
    sceMcDelete(0, 0, "/TESTDIR"); VitaLog("mc delete dir %d", McWait());
}

extern "C" void PortCameraKit(void); /* player.c */
extern "C" void PortGhostTick(int own_place); /* player.c */
extern "C" void PortStandTick(void); /* player.c */
extern "C" void PortSaveMenu(void); /* port/map_3ds.cpp */
/* For testing: with jump.txt beside the log ("chapter N" or "event N"), the
 * game goes there once a story is running, by MioPan's event browser.
 * "list" writes the events and their rooms to the log. */
extern "C" void PortJumpTick(void) /* inside the frame, or a left scene keeps its memory */
{
    if (s_save_asked) {
        s_save_asked = false;
        const char *why = PortSaveHere();
        VitaLog("save button: %s", why ? why : "menu opens");
        if (why) {
            s_save_note = why;
            s_save_note_left = 4;
            s_panel_soon = true;
        }
    }
    static int  state, what, id, wait;
    if (state == 0) {
        state = 3;
        FILE *f = fopen(DATA_DIR "jump.txt", "r");
        if (!f) return;
        char word[16] = "";
        const int got = fscanf(f, "%15s %d", word, &id);
        fclose(f);
        if (got < 1) return;
        what = word[0];
        state = 1;
    }
    if (state == 3) return;
    if (state == 2 && what == 'e') PortStandTick();
    if (state == 2 && what == 'g') {
        /* "ghost 1": before the camera; "ghost N": at her own place, once event N's room is there */
        if (id > 1) MioPanEvents::Step();
        static int settled;
        const bool in = MioPanEvents::CanStartChapter(nullptr);
        settled = in ? settled + 1 : 0;
        if (id == 1 || settled > 150) {
            static bool kit;
            if (id > 1 && !kit) { kit = true; PortCameraKit(); }
            PortGhostTick(id > 1);
        }
        return;
    }
    MioPanEvents::Step();
    if (state == 1 && MioPanEvents::GetCatalogue() != nullptr && MioPanEvents::CurrentChapter() >= 0 &&
        MioPanEvents::CanStartChapter(nullptr) && ++wait > 150) {
        state = 2;
        const auto *all = MioPanEvents::GetCatalogue();
        VitaLog("jump: %c %d", what, id);
        if (what == 'm') McTest();
        if (what == 'k' || what == 'g') { /* "kit": the camera in the bag, and nothing locked */
            PortCameraKit();
        }
        if (what == 's') PortSaveMenu(); /* "save": the save point's menu, anywhere */
        if (what == 'l') {
            for (size_t i = 0; i < all->events.size(); i++) {
                const auto &e = all->events[i];
                if (e.chapter >= 0 && e.chapter <= 1)
                    VitaLog("ev%u ch%d room %d go %d: %s / %s", (unsigned)i, e.chapter, e.place.room,
                            e.go.room, e.trigger.c_str(), e.content.c_str());
            }
        }
        if (what == 'c') MioPanEvents::StartChapter(id);
        if (what == 'e' || (what == 'g' && id > 1)) MioPanEvents::JumpToEvent(id);
    }
}

int MioPan_RmlGameFilesTick(void)
{
    static int have = -1;
    if (have < 0) {
        /* The choice made on the bottom screen last time; Japanese when that disc is there. */
        char  word[12] = "";
        FILE *f = fopen(VOICES_FILE, "r");
        if (f) { if (fscanf(f, "%11s", word) != 1) word[0] = 0; fclose(f); }
        MioPan_UndubSetEnabled(word[0] != 'e');
        word[0] = 0;
        f = fopen(AIM_FILE, "r");
        if (f) { if (fscanf(f, "%11s", word) != 1) word[0] = 0; fclose(f); }
        MioPan_InputSetGyroLook(strcmp(word, "off") != 0);
    }
    /* Runs once a tick: answer HOME and sleep, and let START+SELECT quit. */
    bool quit = !aptMainLoop();
    hidScanInput();
    TouchBrightness();
    const u32 combo = KEY_START | KEY_SELECT;
    if (s_quit_asked) quit = true;
    if (quit || (hidKeysHeld() & combo) == combo) {
        VitaLog("closed by the player");
        PortMovieStop();
        MapStop();
        TapWatchStop();
        DrawCoreStop();
        PresentStop();
        /* The game's threads must finish first: leaving frees the memory they use. */
        MioPan_VoiceShutdown();
        VitaLog("voice thread stopped");
        MioPan_IopHostShutdown();
        VitaLog("sound threads stopped");
        VitaLog("screen timer %s", MioPan_VblankShutdown() ? "stopped" : "DID NOT STOP");
        SDL_Quit();
        VitaLog("threads stopped");
        LogStop();
        _Exit(0);
    }
    if (have < 0) {
        SDL_IOStream *io = SDL_IOFromFile(DATA_DIR "IMG_BD.BIN", "rb");
        have = io != NULL;
        if (!have) Fatal("IMG_BD.BIN is not in the fatalframe2 folder");
        Sint64 size = SDL_GetIOSize(io);
        VitaLog("IMG_BD.BIN found, %lu MB", (unsigned long)(size >> 20));
        /* Proves reads past 2 GB work on this console and SD card. */
        static char sector[2048];
        bool ok = size >= 2048 && SDL_SeekIO(io, size - 2048, SDL_IO_SEEK_SET) == size - 2048 &&
                  SDL_ReadIO(io, sector, 2048) == 2048;
        VitaLog("last sector read: %s", ok ? "OK" : "FAILED");
        SDL_CloseIO(io);
    }
    return 0;
}

/* SDL gives threads a small stack unless told otherwise; the Vita port asks for 256 KB too. */
/* The next thread SDL makes goes to this core, or where SDL wants it. */
static int s_next_core = -9;
Thread __real_threadCreate(ThreadFunc fn, void *arg, size_t stack, int prio, int core, bool detached);
Thread __wrap_threadCreate(ThreadFunc fn, void *arg, size_t stack, int prio, int core, bool detached)
{
    if (s_next_core != -9) {
        const int want = s_next_core;
        s_next_core = -9;
        if (want == 2) { /* the drawing core: after drawing itself */
            svcGetThreadPriority((s32 *)&prio, CUR_THREAD_HANDLE);
            prio += 2;
        }
        Thread t = __real_threadCreate(fn, arg, stack, prio, want, detached);
        if (t) return t;
        VitaLog("core %d refused a thread", want);
    }
    return __real_threadCreate(fn, arg, stack, prio, core, detached);
}

SDL_Thread *__wrap_SDL_CreateThreadRuntime(SDL_ThreadFunction fn, const char *name, void *data,
                                           SDL_FunctionPointer begin, SDL_FunctionPointer end)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)fn);
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, name);
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, data);
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 192 * 1024);
    /* The mixer of 48 voices has the fourth core to itself: it used to take its
     * time from the game's. */
    if (name && strcmp(name, "iop_voice") == 0 && s_fourth) s_next_core = 3;
    if (name && strcmp(name, "movie_decode") == 0 && PresentCore() == 2) s_next_core = 2;
    SDL_Thread *thread = SDL_CreateThreadWithPropertiesRuntime(props, begin, end);
    s_next_core = -9;
    SDL_DestroyProperties(props);
    if (!thread) VitaLog("thread %s not created: %s", name ? name : "?", SDL_GetError());
    return thread;
}

/* Small things the libraries expect. */
int fdatasync(int) { return 0; }
struct sigaction;
int sigaction(int, const struct sigaction *, struct sigaction *) { return 0; }

/* The few Vita kernel calls in shared code. */
int sceKernelExitProcess(int rc) { exit(rc); return 0; }
unsigned long long sceKernelGetProcessTimeWide(void) { return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000000.0); }
int _isatty(int) { return 0; }

}

/* Pacing: the game's 60ths of a second. */
int g_vitaTestLoadMs, g_vitaTestOldPace;
extern void PortStepBegins(u64 tick);
extern void PortStepEnds(u64 tick);

void VitaPaceStepBegins(void) { PortStepBegins(svcGetSystemTick()); }
void VitaPaceStepEnds(void) { PortStepEnds(svcGetSystemTick()); }

int VitaPaceStep(int fields, uint64_t *waited_us)
{
    static u64 due, resumed;
    const u64 field = (u64)(SYSCLOCK_ARM11 / 59.83); /* one screen refresh */
    const u64 step = field * (u64)fields;
    u64 now = svcGetSystemTick();
    s_fields += fields;
    if (resumed) ChooseBeat((float)((now - resumed) * 1000.0 / SYSCLOCK_ARM11), fields);
    due += step;
    if (due > now + step) due = now + step;
    if (now < due) {
        svcSleepThread((s64)((due - now) * 1000000000ull / SYSCLOCK_ARM11));
        *waited_us += (svcGetSystemTick() - now) * 1000000ull / SYSCLOCK_ARM11;
    } else {
        /* Running late, so nothing above blocks: give the sound threads, which
         * have lower priorities, half a millisecond a frame anyway. */
        svcSleepThread(500000);
        if (now - due > step * 3) due = now - step * 3;
    }
    resumed = svcGetSystemTick();
    return 1;
}
