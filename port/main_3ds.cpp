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
#include <unistd.h>
#include <exception>
#include <SDL3/SDL.h>
#include "panel_3ds.h"
#include "gfx_3ds.h"
#include "present_3ds.h"
#include "draw_core_3ds.h"
#include "shape_core_3ds.h"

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
        if (R_FAILED(threadJoin(s_writer, 5000000000ull))) return; /* still writing: the file is its own */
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
static bool s_panel_up; /* from then on our lines go to the log only */
static bool PanelUp(void) { return s_panel_up; }
static int  s_bright;
extern int port_report; /* renderer_3ds.cpp: 1 asks for a list of all that the next picture holds */
extern "C" int port_draw_all; /* gra3dBoundingBox.c */
/* The SAVE button: asked for by a finger, answered inside the game's frame. */
extern "C" const char *PortSaveHere(void); /* map_3ds.cpp */
static bool        s_save_asked;
/* ---- the camera page: view, zoom, and a pad to look round with ---------------
 * The views are MioPan's (ingame/camera/third_person_camera.c, first_person_camera.c). */
extern "C" void PortViewSet(int view);
extern "C" void __appExit(void); /* libctru: ends the services, and leaves the next to be called */
extern "C" void (*__system_retAddr)(void);
#define CAMERA_FILE DATA_DIR "camera.txt"
static int   s_view;         /* 0 the game's, 1 behind her, 2 her eyes */
static float s_zoom = 1.0f;  /* 0.75..3 */
static float s_height;       /* of the camera over where it would be: -450..700 */
static int   s_page; /* PanelPage */
static float s_view_dx, s_view_dy;
static bool  s_view_behind;
extern "C" int PortViewDrag(float *yaw, float *pitch)
{
    if (s_view_dx == 0.0f && s_view_dy == 0.0f) return 0;
    *yaw = s_view_dx * 0.01f; /* across the pad: a bit under half a turn */
    *pitch = -s_view_dy * 0.01f;
    s_view_dx = s_view_dy = 0.0f;
    return 1;
}
extern "C" int PortViewBehind(void)
{
    const bool asked = s_view_behind;
    s_view_behind = false;
    return asked;
}
extern "C" float PortViewFov(float fov) { return 2.0f * atanf(tanf(fov * 0.5f) / s_zoom); }
extern "C" float PortViewHeight(void) { return s_height; }
/* ---- the photo view: the game stands still and the camera is free --------------
 * one_Story_Normal (ingame/ingame.c) asks each step; its camera is in third_person_camera.c. */
extern "C" const char *PortFreezeBlocked(void); /* map_3ds.cpp */
static bool  s_freeze, s_frozen, s_freeze_again, s_photo_asked;
static float s_kept_zoom, s_kept_height;
static char  s_page_note[64];
static u64   s_page_note_until;
static void PageNote(const char *text)
{
    snprintf(s_page_note, sizeof s_page_note, "%s", text);
    s_page_note_until = osGetTime() + 5000;
}
extern "C" int  PortFreezeWanted(void) { return s_freeze; }
extern "C" int  PortFreezeAgain(void)
{
    const bool again = s_freeze_again;
    s_freeze_again = false;
    return again;
}
extern "C" void PortFreezeIs(int on)
{
    if (on == (int)s_frozen) { if (!on) s_freeze = false; return; }
    s_frozen = on != 0;
    if (on) {
        s_kept_zoom = s_zoom;
        s_kept_height = s_height;
        s_zoom = 1.0f;
        s_height = 0.0f;
    } else {
        s_zoom = s_kept_zoom;
        s_height = s_kept_height;
        s_freeze = false;
    }
    s_view_dx = s_view_dy = 0.0f;
    if (on) s_page = kPageCamera;
    VitaLog("photo view %s", on ? "on" : "off");
}
static void CircleRead(circlePosition *c); /* the pad, or the demo's */
/* A step's walk of the camera; L and R take it down and up. */
extern "C" void PortFreezeMove(float *forward, float *right)
{
    circlePosition c;
    CircleRead(&c);
    const float x = c.dx / 155.0f, y = c.dy / 155.0f, much = sqrtf(x * x + y * y);
    const float speed = much < 0.15f ? 0.0f : much > 1.0f ? 40.0f / much : 40.0f * much;
    *forward = y * speed;
    *right = x * speed;
    const u32 held = hidKeysHeld();
    const float lift = (held & KEY_R ? 20.0f : 0.0f) - (held & KEY_L ? 20.0f : 0.0f);
    if (lift != 0.0f) {
        s_height = fmaxf(-450.0f, fminf(700.0f, s_height + lift));
    }
}
/* The newest picture, without the bars at its sides, to the SD card.  A wide one has
 * twice the columns: each line goes in twice, so that it keeps its shape.  The game's thread
 * only copies the picture.  The card is a thread of its own: test 44 stood still
 * while the demo saved one: 17.8 seconds for one photo, a kilobyte at a time. */
static struct { u8 *rows; int w, h, number; bool ok; } s_shot;
static int    s_shot_state; /* 0 none, 1 being written, 2 done */
static Thread s_shot_thread;
static void PhotoWriter(void *)
{
    char path[64];
    int  number = s_shot.number;
    const int bytes = s_shot.w * s_shot.h * 3;
    mkdir(DATA_DIR "photos", 0777);
    for (; number < 1000; number++) {
        struct stat st;
        snprintf(path, sizeof path, DATA_DIR "photos/photo_%03d.bmp", number);
        if (stat(path, &st) != 0) break;
    }
    VitaLog("photo %03d: opening the file", number);
    FILE *f = number < 1000 ? fopen(path, "wb") : NULL;
    bool ok = f != NULL;
    static char buffer[65536]; /* the library's own holds 1 KB, and the card takes 20 ms for each time it is asked */
    if (ok) setvbuf(f, buffer, _IOFBF, sizeof buffer);
    if (ok) {
        u8 head[54] = {'B', 'M'};
        const u32 size = 54 + bytes, at = 54, info = 40, data = bytes;
        const u16 planes = 1, bits = 24;
        memcpy(head + 2, &size, 4);
        memcpy(head + 10, &at, 4);
        memcpy(head + 14, &info, 4);
        memcpy(head + 18, &s_shot.w, 4);
        memcpy(head + 22, &s_shot.h, 4);
        memcpy(head + 26, &planes, 2);
        memcpy(head + 28, &bits, 2);
        memcpy(head + 34, &data, 4);
        ok = fwrite(head, 1, 54, f) == 54;
        VitaLog("photo %03d: writing %d bytes", number, bytes);
        for (int done = 0; ok && done < bytes;) { /* in pieces, so that sound and movies get their turn at the card */
            const int n = bytes - done < 32768 ? bytes - done : 32768;
            ok = fwrite(s_shot.rows + done, 1, n, f) == (size_t)n;
            done += n;
        }
        VitaLog("photo %03d: closing the file", number);
        ok = fclose(f) == 0 && ok;
        if (!ok) remove(path);
    }
    s_shot.number = number;
    s_shot.ok = ok;
    __atomic_store_n(&s_shot_state, 2, __ATOMIC_RELEASE);
}
static void SavePhoto(void)
{
    if (s_shot_state != 0) { PageNote("Still saving the last one."); return; }
    int       columns = 400;
    const u8 *pic = PresentLast(&columns);
    if (pic == NULL) return;
    const int k = columns / 400, w = 320 * k, h = 240 * k, line = w * 3;
    if (s_shot.number == 0) s_shot.number = 1;
    s_shot.w = w;
    s_shot.h = h;
    s_shot.rows = (u8 *)malloc(line * h);
    if (s_shot.rows == NULL) { PageNote("The photo was not saved."); VitaLog("photo: no memory"); return; }
    for (int y = 0; y < h; y++) {      /* a BMP goes up from the bottom, as the screen's columns do */
        u8 *to = s_shot.rows + y * line;
        const u8 *from = pic + (40 * k * 240 + y / k) * 3;
        for (int x = 0; x < w; x++, from += 240 * 3, to += 3) memcpy(to, from, 3);
    }
    VitaLog("photo: copied, %dx%d", w, h);
    s_shot_state = 1;
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_shot_thread = threadCreate(PhotoWriter, NULL, 16 * 1024, prio - 1, -2, false); /* it mostly waits for the card */
    if (!s_shot_thread) PhotoWriter(NULL);
}
/* Once a tick: is the one being written done? */
static void PhotoLook(void)
{
    if (__atomic_load_n(&s_shot_state, __ATOMIC_ACQUIRE) != 2) return;
    if (s_shot_thread) { threadJoin(s_shot_thread, U64_MAX); threadFree(s_shot_thread); s_shot_thread = NULL; }
    free(s_shot.rows);
    s_shot.rows = NULL;
    char note[41];
    snprintf(note, sizeof note, s_shot.ok ? "Saved: photos/photo_%03d.bmp" : "The photo was not saved.", s_shot.number);
    PageNote(note);
    VitaLog("photo %03d: %s", s_shot.number, s_shot.ok ? "saved" : "NOT SAVED");
    s_shot_state = 0;
}
static void PhotoStop(void) /* on leaving: a photo under way is let finish, if it does */
{
    if (s_shot_thread) threadJoin(s_shot_thread, 3000000000ull);
}
/* Once a tick. */
static void FreezeKeys(void)
{
    PhotoLook();
    if (!s_frozen) { s_photo_asked = false; return; }
    if (hidKeysDown() & KEY_B) s_freeze = false;
    if (s_photo_asked || (hidKeysDown() & KEY_A)) {
        s_photo_asked = false;
        SavePhoto();
    }
}
static void HeightTo(float place) /* 0 low, 1 high */
{
    place = place < 0.0f ? 0.0f : place > 1.0f ? 1.0f : place;
    s_height = -450.0f + place * 1150.0f;
    if (fabsf(s_height) < 50.0f) s_height = 0.0f;
}
static float ZoomPlace(void) { return logf(s_zoom / 0.75f) / logf(4.0f); }
static void  ZoomTo(float place)
{
    place = place < 0.0f ? 0.0f : place > 1.0f ? 1.0f : place;
    s_zoom = 0.75f * powf(4.0f, place);
    if (fabsf(s_zoom - 1.0f) < 0.06f) s_zoom = 1.0f;
}
static void SaveCamera(void)
{
    if (s_frozen) return; /* the photo view's own */
    FILE *f = fopen(CAMERA_FILE, "w");
    if (f) { fprintf(f, "%d %.3f %.0f\n", s_view, (double)s_zoom, (double)s_height); fclose(f); }
}
static void LoadCamera(void)
{
    FILE *f = fopen(CAMERA_FILE, "r");
    int   view = 0;
    float zoom = 1.0f, height = 0.0f;
    if (f) {
        if (fscanf(f, "%d %f %f", &view, &zoom, &height) < 2 || view < 0 || view > 2 || !(zoom >= 0.75f && zoom <= 3.0f))
            view = 0, zoom = 1.0f;
        fclose(f);
    }
    s_view = view;
    s_zoom = zoom;
    s_height = height >= -450.0f && height <= 700.0f ? height : 0.0f;
    VitaLog("camera view %d, zoom %.2f, height %.0f", view, (double)zoom, (double)s_height);
}
/* The 3D slider zooms too, when it is moved: down is as it comes, up is three times.
 * The game has no 3D for it.  The touch slider goes on from there. */
static void SliderZoom(void)
{
    static float last = -1.0f;
    static int   settle;
    float v = osGet3DSliderState();
    v = v < 0.03f ? 0.0f : v > 0.97f ? 1.0f : v;
    if (last < 0.0f) {
        last = v;
        VitaLog("3D slider at %.2f", (double)v);
        return;
    }
    if (fabsf(v - last) > 0.015f || (v != last && (v == 0.0f || v == 1.0f))) {
        last = v;
        s_zoom = powf(3.0f, v);
        settle = 30;
    } else if (settle > 0 && --settle == 0) {
        SaveCamera();
        VitaLog("3D slider: zoom %.2f", (double)s_zoom);
    }
}
/* The Game page's Title Screen and Quit. */
extern "C" const char *PortTitleBlocked(void); /* map_3ds.cpp */
static int  s_ask; /* the question on the screen: 0 none, 1 title, 2 quit */
static bool s_quit_asked;
static bool s_title_asked;
static u64  s_title_until;
/* main/main.c, once a step where the game looks for its own reset buttons. */
extern "C" int PortTitleAsked(int locked)
{
    if (!s_title_asked) return 0;
    if (locked) {
        if (osGetTime() > s_title_until) {
            s_title_asked = false;
            PageNote("Not just now: try again.");
        }
        return 0;
    }
    s_title_asked = false;
    VitaLog("title button: back to the title");
    return 1;
}
static int  s_wide = 2; /* 0 off, 1 on, 2 by itself */
static bool s_narrow;   /* what AUTO has settled on */
static bool WideNow(void) { return s_wide == 1 || (s_wide == 2 && !s_narrow); }
static int  s_sharp = 2;
/* The other language's voices (io/miopan_undub.cpp). */
extern "C" int  MioPan_UndubAvailable(void);
extern "C" int  MioPan_UndubGetEnabled(void);
extern "C" void MioPan_UndubSetEnabled(int enable);
#define VOICES_FILE DATA_DIR "voices.txt"
int         port_remake_textures;

extern "C" int  MioPan_InputGetGyroLook(void);
extern "C" void MioPan_InputSetGyroLook(int enable);
extern "C" void MioPan_InputSetFinderAimStick(int stick);

static bool s_fourth; /* there is a fourth core to use */

/* ---- the floor map on the bottom screen (port/map_3ds.cpp) ------------------ */
extern "C" void PortMapWork(void);
extern "C" void PortMapTick(int again);
static int        s_map_there;      /* the game has a map for this place */
static bool       s_map_up, s_map_again;
static LightEvent s_map_event;
static LightLock  s_map_lock = 1;
static Thread     s_map_thread;
static volatile bool s_map_stop;

/* All drawing on the bottom screen is this thread's.  The game's thread did the menu, and
 * a page took it 35 ms: with a number on it that changes every second, that was one late
 * picture a second (found in test 52). */
static volatile int s_map_wanted;
static void PanelWork(void);
static void MapWorker(void *)
{
    while (true) {
        LightEvent_Wait(&s_map_event);
        if (s_map_stop) return;
        PanelWork();
        if (__atomic_exchange_n(&s_map_wanted, 0, __ATOMIC_ACQ_REL)) PortMapWork();
    }
}
static bool BottomSignal(void)
{
    static bool tried;
    if (!tried) {
        tried = true;
        LightEvent_Init(&s_map_event, RESET_ONESHOT);
        /* Below everything there: the mixer and the shaping of bodies go first. */
        if (s_fourth) s_map_thread = threadCreate(MapWorker, NULL, 32 * 1024, 0x3F, 3, false);
        if (!s_map_thread) s_map_thread = threadCreate(MapWorker, NULL, 32 * 1024, 0x3F, 0, false);
        if (!s_map_thread) VitaLog("map: no thread");
    }
    if (s_map_thread) LightEvent_Signal(&s_map_event);
    return s_map_thread != NULL;
}
extern "C" void PortMapSignal(void)
{
    __atomic_store_n(&s_map_wanted, 1, __ATOMIC_RELEASE);
    BottomSignal();
}
static void MapStop(void)
{
    PhotoStop();
    if (!s_map_thread) return;
    s_map_stop = true;
    LightEvent_Signal(&s_map_event);
    if (R_SUCCEEDED(threadJoin(s_map_thread, 3000000000ull))) threadFree(s_map_thread);
    else VitaLog("map: its thread did not stop");
    s_map_thread = NULL;
}
extern "C" void PortMapLock(int lock) { lock ? LightLock_Lock(&s_map_lock) : LightLock_Unlock(&s_map_lock); }
extern "C" void PortMapAvailable(int there) { s_map_there = there; }
/* The bottom screen has one picture, and it is on show all the time: drawn there directly,
 * the paper was seen for a moment without its writing.  So all is drawn here, out of sight,
 * and only the columns that came out different go to the screen. */
static unsigned short *Screen(void) { return (unsigned short *)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL); }
static unsigned short *Canvas(void)
{
    static unsigned short *canvas;
    if (!canvas) canvas = (unsigned short *)calloc(320 * 240, 2);
    return canvas ? canvas : Screen();
}
static void ShowCanvas(void)
{
    const unsigned short *from = Canvas();
    unsigned short       *to = Screen();
    int first = -1, last = -1;
    for (int x = 0; x < 320; x++) {
        if (from != to && memcmp(to + x * 240, from + x * 240, 480) == 0) continue;
        if (from != to) memcpy(to + x * 240, from + x * 240, 480);
        if (first < 0) first = x;
        last = x;
    }
    if (first < 0) return;
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)(to + first * 240), (last - first + 1) * 480); /* this core's own */
    GSPGPU_FlushDataCache(to + first * 240, (last - first + 1) * 480);
}
static void PanelFill(PanelView *v);
/* What the menu should look like, from the game's thread to that one. */
struct PanelAsk { PanelView v; char note[64], say[64]; bool fresh, draw, map; };
static PanelAsk  s_panel_ask;        /* under s_panel_lock */
static PanelAsk  s_panel_now;        /* the bottom thread's own */
static LightLock s_panel_lock = 1;
static void PanelWork(void)
{
    LightLock_Lock(&s_panel_lock);
    const bool fresh = s_panel_ask.fresh, draw = s_panel_ask.draw;
    if (fresh) {
        s_panel_now = s_panel_ask;
        s_panel_ask.fresh = s_panel_ask.draw = false;
    }
    LightLock_Unlock(&s_panel_lock);
    if (!fresh) return;
    PanelView &v = s_panel_now.v;
    if (v.note) v.note = s_panel_now.note;
    if (v.say) v.say = s_panel_now.say;
    if (!draw || s_map_stop) return;
    PanelDraw(Canvas(), v);
    ShowCanvas();
}
extern "C" unsigned short *PortBottomBegin(void) { return s_panel_now.map && !s_map_stop ? Canvas() : NULL; }
extern "C" void PortBottomEnd(void)
{
    if (!s_panel_now.map || s_map_stop) return;
    PanelOverMap(Canvas(), s_panel_now.v);
    ShowCanvas();
}
/* ---- the menu (port/panel_3ds.cpp draws it) ---------------------------------- */
extern "C" int  PortFinderUp(void); /* miopan_input.cpp */
extern "C" void PortShadowsSet(int on); /* renderer_3ds.cpp */
#define PANEL_FILE DATA_DIR "picture.txt"
#define BRIGHT_FILE DATA_DIR "brightness.txt"
#define AIM_FILE DATA_DIR "motion_aim.txt"
static int   s_shadows = 1;
static int   s_pressed;       /* PanelId under the finger */
static float s_rate;
static int   s_chip_now;
static bool  s_shadows_tried; /* they have drawn for a while without trouble */
static void  PanelAct(int id);
#define TRY_FILE DATA_DIR "shadows_first_try.txt"

static void OneWord(const char *path, const char *word)
{
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", word); fclose(f); }
}
static void SavePanel(void)
{
    char text[32];
    snprintf(text, sizeof text, "%d %d %d", s_wide, s_sharp, s_shadows);
    OneWord(PANEL_FILE, text);
}
#include "demo_3ds.inc"
static int s_every = 1, s_patience = 6; /* the rhythm: a picture every so many steps, and how slow it is to go faster */
#include "speed_3ds.inc"

static void CircleRead(circlePosition *c)
{
    hidCircleRead(c);
    if (!s_demo.on) return;
    c->dx = (s16)(s_demo.stick_x * 150.0f);
    c->dy = (s16)(s_demo.stick_y * 150.0f);
}
static void LoadPanel(void)
{
    FILE *f = fopen(PANEL_FILE, "r");
    int   wide, sharp, shadows;
    if (f) {
        if (fscanf(f, "%d %d %d", &wide, &sharp, &shadows) == 3 && wide >= 0 && wide <= 2 && sharp >= 0 && sharp <= 2)
            s_wide = wide, s_sharp = sharp, s_shadows = shadows != 0;
        fclose(f);
    }
    /* New in test 41 and never run before with the game: should the first go stop the
     * console, the next start is without them. */
    struct stat st;
    if (s_shadows && stat(TRY_FILE, &st) == 0) {
        s_shadows = 0;
        VitaLog("shadows: the last start ended with them on trial, so they are off");
        remove(TRY_FILE);
        SavePanel();
    }
    PortShadowsSet(s_shadows);
    GfxSetWide(WideNow());
    GfxSetSharp(s_sharp);
    s_demo.there = stat(DATA_DIR "demo.txt", &st) == 0;
    static PanelView v; /* makes the paper, which takes a moment */
    v.page = kPageGame;
    unsigned short *nowhere = (unsigned short *)malloc(320 * 240 * 2);
    if (nowhere) PanelDraw(nowhere, v);
    free(nowhere);
    VitaLog("picture %s, textures %d, shadows %s%s", s_wide == 2 ? "auto" : s_wide ? "800" : "400", s_sharp,
            s_shadows ? "on" : "off", s_demo.there ? ", demo.txt found" : "");
}
/* The trial of the shadows: a mark on the card before the first, gone after a few hundred steps. */
extern "C" void PortShadowTrial(void)
{
    static int n;
    if (s_shadows_tried) return;
    if (n == 0) OneWord(TRY_FILE, "The first shadows of this session are being drawn.");
    if (++n < 300) return;
    s_shadows_tried = true;
    remove(TRY_FILE);
    VitaLog("shadows: 300 drawn, all well");
}

static void PanelFill(PanelView *v)
{
    memset(v, 0, sizeof *v); /* compared as bytes */
    v->page = s_page;
    v->pressed = s_pressed;
    v->map = s_map_there;
    v->frozen = s_frozen;
    v->demo = s_demo.there;
    v->view = s_view;
    v->zoom = s_zoom;
    v->zoom_place = ZoomPlace();
    v->height_place = (s_height + 450.0f) / 1150.0f;
    v->wide = s_wide == 2 ? 0 : s_wide == 1 ? 1 : 2;
    v->sharp = GfxCanSharp() ? s_sharp : -1;
    v->shadows = s_shadows;
    v->bright = s_bright;
    v->aim = MioPan_InputGetGyroLook() != 0;
    static u64  voices_next; /* asking goes through the whole list of files */
    static bool voices_there;
    if (osGetTime() >= voices_next) { voices_there = MioPan_UndubAvailable() != 0; voices_next = osGetTime() + 1000; }
    v->voices = voices_there ? MioPan_UndubGetEnabled() != 0 : -1;
    if (s_page == kPageOptions || (s_page == kPageMap && s_map_there)) { /* only these show them */
        v->rate10 = (int)(s_rate * 10.0f + 0.5f);
        v->chip = s_page == kPageOptions ? s_chip_now : 0;
    }
    v->sound = PortSoundState();
    v->ask = s_ask;
    if (osGetTime() < s_page_note_until) v->note = s_page_note;
    else if (PortFinderUp() && !s_frozen && !s_demo.on) v->note = "Drag anywhere to aim";
    if (s_demo.on && s_demo.say[0]) v->say = s_demo.say;
    if (s_demo.on && s_demo.ring) { v->tap = 1 + s_demo.ring / 2; v->tap_x = s_demo.x; v->tap_y = s_demo.y; }
}
/* Draws the menu if anything on it is not as it was.  Once a tick. */
static void PanelRefresh(void)
{
    static PanelView was;
    static char      was_note[64], was_say[64];
    static bool      was_up;
    if (!s_panel_up) { was_up = false; return; }
    PanelView v;
    PanelFill(&v);
    const bool words = strcmp(was_note, v.note ? v.note : "") != 0 || strcmp(was_say, v.say ? v.say : "") != 0;
    if (!was_up || words || memcmp(&v, &was, sizeof v) != 0) {
        const bool map = s_page == kPageMap && s_map_there && !s_ask;
        const bool tabs = !was_up || map != s_map_up || v.pressed != was.pressed || v.page != was.page || v.tap || was.tap;
        s_map_up = map;
        LightLock_Lock(&s_panel_lock);
        s_panel_ask.v = v;
        snprintf(s_panel_ask.note, sizeof s_panel_ask.note, "%s", v.note ? v.note : "");
        snprintf(s_panel_ask.say, sizeof s_panel_ask.say, "%s", v.say ? v.say : "");
        s_panel_ask.map = map;
        s_panel_ask.fresh = true;
        if (!map || tabs) s_panel_ask.draw = true;
        LightLock_Unlock(&s_panel_lock);
        if (!BottomSignal()) PanelWork();
        if (map) s_map_again = true; /* and the map's thread paints under what lies on it */
        was = v;
        was_up = true;
        snprintf(was_note, sizeof was_note, "%s", v.note ? v.note : "");
        snprintf(was_say, sizeof was_say, "%s", v.say ? v.say : "");
    }
}
extern "C" void PortMapFrame(void) /* once a drawn picture, on the game's thread */
{
    const bool again = s_map_again && s_map_up;
    if (again) s_map_again = false;
    PortMapTick(again);
}

/* What a button does, once the finger is lifted from it. */
static void PanelAct(int id)
{
    if (id >= kTabMap && id <= kTabGame) {
        s_page = id - kTabMap;
        if (s_page != kPageCamera) s_freeze = false;
        return;
    }
    if (id >= kView0 && id <= kView2) {
        if (s_view == id - kView0) return;
        s_view = id - kView0;
        PortViewSet(s_view);
        SaveCamera();
        VitaLog("camera view %d", s_view);
        return;
    }
    if (id >= kWide0 && id <= kWide2) {
        s_wide = id == kWide0 ? 2 : id == kWide1 ? 1 : 0;
        GfxSetWide(WideNow());
        if (!s_demo.on) SavePanel();
        VitaLog("wide picture %s", s_wide == 2 ? "auto" : s_wide ? "on" : "off");
        return;
    }
    if (id >= kSharp0 && id <= kSharp2) {
        if (!GfxCanSharp()) return;
        s_sharp = id - kSharp0;
        GfxSetSharp(s_sharp);
        if (!s_demo.on) SavePanel();
        VitaLog("textures %d", s_sharp);
        return;
    }
    if (id == kShadow0 || id == kShadow1) {
        s_shadows = id == kShadow1;
        PortShadowsSet(s_shadows);
        if (!s_demo.on) SavePanel();
        VitaLog("shadows %s", s_shadows ? "on" : "off");
        return;
    }
    if (id >= kBright1 && id <= kBright4) {
        s_bright = id - kBright1 + 1;
        char text[8];
        snprintf(text, sizeof text, "%d", s_bright);
        if (!s_demo.on) OneWord(BRIGHT_FILE, text);
        VitaLog("brightness %d of 4", s_bright);
        return;
    }
    switch (id) {
    case kTurn: s_view_behind = true; break;
    case kReset: s_zoom = 1.0f; s_height = 0.0f; s_view_behind = s_view == 0; SaveCamera(); break;
    case kFreeze:
        if (const char *why = PortFreezeBlocked()) PageNote(why);
        else s_freeze = true;
        break;
    case kGoOn: s_freeze = false; break;
    case kPhoto: s_photo_asked = true; break;
    case kOver: s_freeze_again = true; s_zoom = 1.0f; s_height = 0.0f; break;
    case kAim0: case kAim1:
        MioPan_InputSetGyroLook(id == kAim1);
        OneWord(AIM_FILE, id == kAim1 ? "on" : "off");
        VitaLog("motion aiming %s", id == kAim1 ? "on" : "off");
        break;
    case kVoice0: case kVoice1:
        if (!MioPan_UndubAvailable()) { PageNote("That needs your Japanese disc."); break; }
        MioPan_UndubSetEnabled(id == kVoice1);
        OneWord(VOICES_FILE, id == kVoice1 ? "japanese" : "english");
        PageNote("From the next line spoken");
        VitaLog("voices: %s, from the next line spoken", id == kVoice1 ? "Japanese" : "English");
        break;
    case kSave: s_save_asked = true; break;
    case kControls: s_page = kPageControls; break;
    case kBack: s_page = kPageGame; break;
    case kReport: port_report = 1; PageNote("Looking..."); break;
    case kDemo: DemoStart(); break;
    case kSpeed: TrialStart(); break;
    case kTitle_:
        if (const char *why = PortTitleBlocked()) PageNote(why);
        else s_ask = 1;
        break;
    case kQuit: s_ask = 2; break;
    case kNo: s_ask = 0; break;
    case kYes:
        if (s_ask == 2) { s_quit_asked = true; PageNote("Closing..."); }
        else { s_title_asked = true; s_title_until = osGetTime() + 10000; PageNote("Going to the title..."); }
        s_ask = 0;
        break;
    default: break;
    }
}

/* The finger, the player's or the demo's.  Once a tick. */
static float s_drag_dx, s_drag_dy; /* the Camera Obscura's aim */
static void TouchPanel(void)
{
    static bool was, aiming;
    static int  held;           /* what it came down on */
    static u64  since;
    static int  last_x, last_y;
    touchPosition at = {};
    bool now = s_panel_up && (hidKeysHeld() & KEY_TOUCH) != 0;
    if (now) hidTouchRead(&at);
    if (s_demo.on) { now = s_demo.down; at.px = (u16)s_demo.x; at.py = (u16)s_demo.y; }
    const int x = at.px, y = at.py;
    PanelView v;
    PanelFill(&v);
    if (now && !was) {
        held = PanelHit(v, x, y);
        /* The whole screen aims a raised camera; only the camera page's Freeze can be pressed. */
        aiming = PortFinderUp() && !s_frozen && held != kFreeze;
        if (aiming) held = kNothing;
        since = osGetTime();
        s_pressed = held;
    } else if (now && aiming) {
        const float k = 1456.0f / 320.0f; /* across the screen as across the Vita's picture */
        s_drag_dx += (x - last_x) * k;
        s_drag_dy += (y - last_y) * k;
    } else if (now && held == kPad) {
        s_view_dx += x - last_x;
        s_view_dy += y - last_y;
    } else if (now && held != kNothing && held != kZoom && held != kHeight) {
        s_pressed = PanelHit(v, x, y) == held ? held : (int)kNothing;
        if (held == kReport && s_pressed == held && since != 0 && osGetTime() - since > 1000) {
            since = 0;
            GfxSavePicture(); /* everything, game textures too: for the owner only */
            PageNote("Saving all of the picture, wait...");
        }
    }
    if (now && held == kZoom) ZoomTo((x - 24) / 272.0f);
    if (now && held == kHeight) HeightTo(1.0f - (y - 114) / 78.0f);
    if (!now && was) {
        const int id = s_pressed;
        s_pressed = kNothing;
        if (held == kZoom || held == kHeight || held == kPad) { if (!s_demo.on) SaveCamera(); }
        else if (id != kNothing && id == held && since != 0) PanelAct(id);
        held = kNothing;
        aiming = false;
    }
    if (!PortFinderUp()) s_drag_dx = s_drag_dy = 0;
    last_x = x; last_y = y;
    was = now;
    if (port_report < 0) { /* it is written: its number */
        char note[60];
        snprintf(note, sizeof note, "Saved: report_%03d.txt", -port_report);
        PageNote(port_report == -999 ? "Not saved: is the card full?" : note);
        port_report = 0;
    }
    /* Two files when a whole picture is asked for: as it is, then with nothing left out as
     * off the screen, to tell a shape skipped by mistake from one drawn wrong. */
    static int first, wait;
    if (wait > 0 && --wait == 0) GfxSavePicture();
    if (const int saved = GfxSavedPicture()) {
        if (saved > 0 && first == 0) { first = saved; port_draw_all = 1; wait = 6; }
        else {
            char note[60];
            snprintf(note, sizeof note, saved > 0 ? "Saved: picture%d.bin and picture%d.bin" : "Not saved: is the card full?", first, saved);
            PageNote(note);
            first = port_draw_all = 0;
        }
    }
    PanelRefresh();
}

/* Once a step, drawn or not: every second the numbers are worked out anew. */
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
    if (secs < 1.0) return;
    s_rate = (float)(pictures / secs);
    s_chip_now = pictures ? (int)(chip / pictures + 0.5f) : 0;
    s_panel_up = true;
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
static int s_position, s_beat_changes;
/* At a picture every step, work a little over the step's time need not halve the rate: when
 * the game is late by half a step, one picture is left out, and it has caught up. */
static constexpr float kStretch = 1.25f; /* some 23 pictures of 30 are left then */
static bool s_late;
int PortBeatChanges(void) { const int n = s_beat_changes; s_beat_changes = 0; return n; }

static u64 s_step_from; /* when this step's work began, system ticks */
void PortFrameBegins(void)
{
    s_step_from = svcGetSystemTick();
    port_step++;
    if (s_position >= s_every) s_position = 0;
    /* The game photographs the step it is in, so the first ones are all drawn. */
    static int photo_steps;
    photo_steps = PortPhotoTaking() ? photo_steps + 1 : 0;
    if (photo_steps > 0 && photo_steps < 6) s_position = 0;
    static bool left_out;
    if (s_every == 1 && s_position == 0 && s_late && !left_out && photo_steps == 0 &&
        (!s_trial.on || kTrials[s_trial.at].free == 1)) s_position = 1;
    left_out = s_every == 1 && s_position != 0;
    port_skip_draw = s_position != 0;
    s_position++;
}

/* AUTO width.  The 800-wide picture is twice the dots for the graphics chip.  Go to 400
 * where that buys a quicker rhythm, and to 800 where the chip has the time.  What the other
 * width costs is tried, not worked out: 800 took from 1.65 to 2.8 times what 400 did (tests
 * 50 to 54 on a console).  Until it is known here, the worst is expected: a try of 800 that
 * fails is seconds at half the rate (test 54, shadows off). */
static int  WidthKey(void) { return s_shadows | s_sharp << 1 | s_wide << 4; }
/* The chip is slower while the processor works: 17 ms at every second step were more than 31
 * at every one (test 60, 800 columns).  So a quicker rhythm that fits on paper may not last,
 * again and again.  How often in a row it did not: */
static int s_bounced;
static void ChooseWidth(float step, float drawn, float thought, float chip)
{
    constexpr float kWorst = 2.8f;
    static int   seen, for_narrow, for_wide, before, wait = 45, retry = 10, key = -1;
    static int   since = 1000;     /* pictures since the last change */
    static bool  trying;           /* 400, to see what it does */
    static bool  for_bounce;   /* and that because 800 could not keep a quicker rhythm */
    static bool  held_back;        /* 800 kept the rhythm slow here: not again in this scene */
    static float settled;          /* what 400 takes in it */
    static float mean, wide_chip, failed_at, ratio = kWorst, known_at; /* ratio: as found at 400 taking known_at */
    since++;
    if (key != WidthKey())         /* another picture altogether: what was found holds no more */
    {
        key = WidthKey();
        trying = false;
        for_narrow = for_wide = seen = s_bounced = 0;
        held_back = false;
        wait = 45;
        retry = 10;
        ratio = kWorst;
    }
    if (s_wide != 2 || s_trial.on) return;
    if (since < 6)
    {
        seen = 0;
        return; /* the last change is still on its way through */
    }
    mean = seen++ == 0 ? chip : mean + (chip - mean) * 0.3f;
    if (seen < 5) return;
    const auto beats = [&](float ms, float work) {
        int n = 1;
        while (n < 3 && (work + (n - 1) * thought > n * step * (n == 1 ? kStretch - 0.05f : 0.97f) || ms + 2.0f > n * step)) n++;
        return n;
    };
    const auto other_scene = [](float ms, float then) { return ms > then * 1.25f || ms < then * 0.8f; };
    const int fits = beats(mean, drawn), now = s_bounced >= 2 && fits < 2 ? 2 : fits;
    if (!s_narrow)
    {
        if (retry > 10 && other_scene(mean, failed_at)) retry = 10;
        /* Worth a try when the processors could keep up, and the chip with a third of its time. */
        const bool may = now > 1 && beats(mean * 0.35f, drawn * 0.94f) < now;
        for_narrow = may ? for_narrow + 1 : 0;
        const bool failed = since < 200 && s_bounced >= 1;
        if (since < 60 || failed) /* it has just come from 400, which did better */
        {
            if (for_narrow < 3 && !failed) return;
            held_back = failed;
            settled = 0.0f;
            ratio = known_at > 1.0f ? mean / known_at : kWorst;
            ratio = ratio < 1.5f ? 1.5f : ratio;
            wait = wait < 600 ? wait * 2 : 1200;
        }
        else
        {
            if (for_narrow < retry) return;
            before = now;
            for_bounce = s_bounced >= 2;
            wide_chip = mean;
            trying = true;
            wait = 45;
        }
    }
    else if (trying)
    {
        if (seen < 12) return;
        trying = false;
        known_at = mean;
        ratio = mean > 1.0f ? wide_chip / mean : kWorst;
        ratio = ratio < 1.5f ? 1.5f : ratio;
        if (now < before)
        {
            VitaLog("wide picture by itself: 400 it is (chip %.1f ms, was %.1f)", (double)mean, (double)wide_chip);
            retry = 10;
            held_back = for_bounce;
            settled = 0.0f;
            return;
        }
        failed_at = wide_chip;
        retry = retry < 160 ? retry * 4 : 160; /* nothing gained: back, and not again soon */
    }
    else
    {
        if (held_back)
        {
            for_wide = 0;
            if (since < 120) return; /* the rhythm settles first: it changes the chip's time too */
            if (settled == 0.0f) settled = mean;
            if (!other_scene(mean, settled)) return;
            held_back = false;
        }
        if (ratio < kWorst && other_scene(mean, known_at)) ratio = kWorst;
        for_wide = beats(mean * ratio, drawn * 1.06f) <= now ? for_wide + 1 : 0;
        if (for_wide < wait) return;
        known_at = mean;
    }
    s_narrow = !s_narrow;
    for_narrow = for_wide = since = seen = s_bounced = 0;
    s_patience = 6; /* the rhythm may follow at once */
    GfxSetWide(!s_narrow);
    VitaLog("wide picture by itself: %s (chip %.1f ms, step %.1f, drawn %.1f)", s_narrow ? "off" : "on",
            (double)mean, (double)thought, (double)drawn);
}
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

    static unsigned stalls, told;
    unsigned what[7];
    if (const unsigned n = PresentStalls(what); n != stalls) {
        stalls = n;
        if (told++ < 12) VitaLog("screen: waited too long (%u): given %u shown %u done %u kept %u, refresh %u ready %x next %u, work %.0f ms",
                                 n, what[0], what[1], what[2], what[3], what[4], what[5], what[6], (double)ms);
    }
    /* The waiting comes at the end of a step, so its work is the first part. */
    if (s_trial.on && ms > 0.0f) GfxCoreWorked(s_step_from, s_step_from + (u64)((double)ms * SYSCLOCK_ARM11 / 1000.0));
    TrialStep(ms);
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
    chip = WideNow() ? WIDTH_TEST : NARROW_TEST;
#endif
    static int key = -1;
    if (key != WidthKey()) { key = WidthKey(); s_patience = 6; }
    ChooseWidth(step, drawn, thought, chip);
    int want = 1;
    /* Going faster asks for a little room to spare, or it would not last. */
    while (want < 3 && (drawn + (want - 1) * thought > want * step * (want > 1 ? (want < s_every ? 0.97f : 0.99f) : want < s_every ? kStretch - 0.05f : kStretch) ||
                        chip + 2.0f > want * step)) want++;
    if (s_trial.on && kTrials[s_trial.at].free != 1) want = s_every = kTrials[s_trial.at].free == 2 ? 3 : kTrials[s_trial.at].free == 3 ? 1 : 2;
    static int held, told_beat;
    held++;
    if (held > 60 && s_every == 1) s_bounced = 0;
    if (want > s_every) {
        down = 0;
        if (++up >= 3) {
            /* A quicker rhythm that did not last: wait longer before the next try. */
            s_patience = held < 60 ? (s_patience < 24 ? s_patience * 2 : 48) : 6;
            s_bounced = held < 60 ? s_bounced + 1 : 0;
            if (s_trial.on || told_beat++ < 40)
                VitaLog("rhythm: every %d, not %d, after %d pictures: chip %.1f ms (%.1f handing over), game core %.1f", want, s_every, held,
                        (double)chip, (double)GfxHandOverMs(), (double)drawn);
            s_every = want; up = held = 0; s_beat_changes++;
        }
    } else if (want < s_every) {
        up = 0;
        if (++down >= s_patience) { s_every = want; down = held = 0; s_beat_changes++; }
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

/* ---- the watchdog ------------------------------------------------------------
 * The tap thread runs whatever happens to the game.  No step for ten seconds: it
 * writes where everything stood to stuck.txt, and from then on START+SELECT, held,
 * leaves at once, since the game can no longer answer them itself. */
extern "C" u32 __exidx_start;
extern "C" { const char *volatile port_where = "starting"; void MioPan_LogFlush(void); }
extern "C" unsigned int port_step;
/* Where a thread is cannot be asked for here, but its stack can be read: every word on it that
 * comes right after a call in the program's code.  Oldest first; what the thread has left again
 * follows after what it is in, so read until the chain breaks (tools/where.py finds the names). */
static const u32 *s_main_top;
static void StackNote(FILE *f, const char *who, const u32 *top, u32 bytes)
{
    const u32 from = 0x00100000, to = (u32)&__exidx_start & ~0xfffu; /* code only */
    fprintf(f, "%s:", who);
    int n = 0;
    for (const u32 *p = top; n < 160 && p > top - bytes / 4; p--) {
        const u32 w = *(const volatile u32 *)p;
        if ((w & 3) != 0 || w < from + 4 || w >= to) continue;
        const u32 call = *(const volatile u32 *)(w - 4);
        const bool bl = (call & 0x0f000000u) == 0x0b000000u || (call & 0xfe000000u) == 0xfa000000u || (call & 0x0ffffff0u) == 0x012fff30u;
        if (bl) { fprintf(f, " %lx", (unsigned long)w); n++; }
    }
    fprintf(f, "\n");
}
/* The game found something wrong.  On the PS2 it then stops for good; here it says so and goes on. */
extern "C" void PortGameError(const char *text)
{
    static int said;
    if (said++ < 30) { VitaLog("GAME ERROR (the PS2 would stop here): %s", text); MioPan_LogFlush(); }
}
extern "C" void PortScriptStopped(int ghost, int order, int blink)
{
    static int said;
    if (said++ < 30) { VitaLog("GAME ERROR: ghost %d's %s never waits, at order %02x; made to", ghost, blink ? "blink" : "script", order); MioPan_LogFlush(); }
}
extern "C" int PortAngle(float *a)
{
    if (__builtin_expect(__builtin_fabsf(*a) < 1.0e5f, 1)) return 1;
    static int said;
    if (said++ < 10) VitaLog("GAME ERROR: an angle of %g, made 0", (double)*a);
    *a = 0.0f;
    return 1;
}

static void WatchStep(u32 buttons)
{
    static unsigned step;
    static u64      last, still; /* ms; a gap in this thread's own time is sleep mode or HOME, not a freeze */
    static bool     told;
    static int      held;
    const u64 now = osGetTime();
    const unsigned at = __atomic_load_n(&port_step, __ATOMIC_RELAXED);
    const u64 gap = now - last;
    last = now;
    if (at != step) { step = at; still = 0; told = false; held = 0; return; }
    if (gap < 200) still += gap;
    if (still < 10000 || at < 100) return;
    if (!told) {
        told = true;
        u32 left = 0;
        const u32 running = DrawCoreRunning(&left);
        const u64 chip = __atomic_load_n(&g_chip_since, __ATOMIC_RELAXED);
        FILE *f = fopen(DATA_DIR "stuck.txt", "w");
        if (f) {
            fprintf(f, "test 65: no step for ten seconds (this can also be slow loading)\n");
            fprintf(f, "step %u, the game was at: %s\n", at, port_where);
            fprintf(f, "drawing core: call %08lx, %lu words waiting\n", (unsigned long)running, (unsigned long)left);
            fprintf(f, "graphics chip: %s", chip ? "being waited for, " : "not being waited for\n");
            if (chip) fprintf(f, "%lu ms\n", (unsigned long)((svcGetSystemTick() - chip) / (SYSCLOCK_ARM11 / 1000)));
            fflush(f); /* should what follows go wrong, this much is there */
            if (s_main_top) StackNote(f, "the game's calls", s_main_top, 96 * 1024);
            fclose(f);
        }
        MioPan_LogFlush();
    }
    const u32 combo = KEY_START | KEY_SELECT;
    held = (buttons & combo) == combo ? held + 1 : 0;
    if (held > 60) { /* half a second */
        if (!envIsHomebrew()) { if (__system_retAddr) __system_retAddr(); svcExitProcess(); }
        _Exit(1);
    }
}
static void TapWatch(void *)
{
    u32 before = RawButtons();
    while (!s_tap_stop) {
        const u32 now = RawButtons();
        WatchStep(now);
        __atomic_fetch_or(&s_taps, now & ~before, __ATOMIC_RELAXED);
        before = now;
        svcSleepThread(8000000);
    }
}

static void TapWatchStart(void)
{
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_tap_thread = threadCreate(TapWatch, NULL, 16 * 1024, prio - 1, -2, false);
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
    if (i < 2) CircleRead(&c); else hidCstickRead(&c);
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
    s_map_stop = true; /* nothing more on the bottom screen but what follows */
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

struct VitaMotionSample { uint64_t ns; float w[3]; }; /* as in vita_port.h */
/* ---- aiming the Camera Obscura by turning the console, or with a finger ---- */

extern "C" int PortFinderUp(void); /* miopan_input.cpp */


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
    static const float fill[4] = {3.0f, 3.5f, 4.0f, 7.0f};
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
    /* The last session's is kept: after a crash the game is often started again first. */
    remove(DATA_DIR "log_previous.txt");
    rename(DATA_DIR "log.txt", DATA_DIR "log_previous.txt");
    s_log = fopen(DATA_DIR "log.txt", "w");
    LogStart();
    std::set_terminate(Terminate);
    bool n3ds = false; APT_CheckNew3DS(&n3ds);
    osSetSpeedupEnable(true);
    VitaLog("Fatal Frame II 3DS, test 65 (tidied up)");
    VitaLog("built %s %s, %s", __DATE__, __TIME__, n3ds ? "New 3DS" : "OLD 3DS");
    VitaLog("log: %s", s_log ? "sdmc:/fatalframe2/log.txt" : "FAILED TO OPEN");
    VitaLogMemory("boot");
    VitaLog("started from: %s", envIsHomebrew() ? "a .3dsx" : "the HOME menu (.cia)");
    if (n3ds) AskForFourthCore();
    if (s_fourth) VitaLog("shaping bodies: %s", ShapeCoreStart() ? "on the fourth core" : "no thread for it");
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
    LoadPanel();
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
        if (why) PageNote(why);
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
        LoadCamera();
    }
    /* Runs once a tick: answer HOME and sleep, and let START+SELECT quit. */
    if (!s_main_top) s_main_top = (const u32 *)(((u32)__builtin_frame_address(0) + 512) & ~3u); /* the step's calls lie below */
    bool quit = !aptMainLoop();
    hidScanInput();
    port_where = "the menu";
    DemoTick();
    TrialTick();
    TouchPanel();
    SliderZoom();
    port_where = "saving a photo";
    FreezeKeys();
    port_where = "the game's own step";
    /* The Camera Obscura: the circle pad walks, the C-stick aims.  The game has it the other way
     * round.  Each step too, for the same reason. */
    MioPan_InputSetFinderAimStick(2 /* MIOPAN_FINDER_AIM_RIGHT */);
    PortViewSet(s_view); /* each step: the settings file is read after camera.txt, and has its own */
    const u32 combo = KEY_START | KEY_SELECT;
    if (s_quit_asked) quit = true;
    if (quit || (hidKeysHeld() & combo) == combo) {
        VitaLog("closed by the player");
        if (!s_shadows_tried) remove(TRY_FILE); /* left in good order: no verdict yet */
        PortMovieStop();
        MapStop();
        TapWatchStop();
        DrawCoreStop();
        ShapeCoreStop();
        GfxFinish();
        PresentStop();
        VitaLog("drawing stopped");
        /* The game's threads must finish first: leaving frees the memory they use. */
        MioPan_VoiceShutdown();
        VitaLog("voice thread stopped");
        MioPan_IopHostShutdown();
        VitaLog("sound threads stopped");
        VitaLog("screen timer %s", MioPan_VblankShutdown() ? "stopped" : "DID NOT STOP");
        SDL_Quit();
        VitaLog("threads stopped");
        LogStop();
        if (!envIsHomebrew()) {
            /* The usual way out unmaps the memory first, and the system library's own threads have
             * their stacks in it: one woken by the screen's next refresh in between would crash.
             * The kernel takes it all back by itself. */
            __appExit();
            if (__system_retAddr) __system_retAddr(); /* tells the HOME Menu */
            svcExitProcess();
        }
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
    s_late = now > due + step / 2;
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
