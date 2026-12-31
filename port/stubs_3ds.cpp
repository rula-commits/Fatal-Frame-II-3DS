/* Stand-ins for the Vita graphics shortcuts, and timing totals.
 * Compiled with the game's flags.  AGPL-3.0, like MioPan. */

#include "vita_lit.h"
#include "vita_port.h"
#include "miopan/miopan_profiler.h"
#include <SDL3/SDL.h>
#include <malloc.h>
#include <string.h>
#include "gfx_3ds.h"
#include "draw_core_3ds.h"
#include "shape_core_3ds.h"

extern "C" unsigned long long svcGetSystemTick(void);
#define TICKS_PER_MS 268123.480

/* ---- shortcuts that only the GPU renderer has: all off ------------------- */
extern "C" { unsigned int g_vitaPrelightGeneration; }
int g_vitaOpt2 = 1, g_vitaOpt7 = 1, g_vitaDetail = 0, g_vitaVerify = 0;
int VitaLitEnabled(void) { return 0; }
float *VitaResidentBaked(unsigned, unsigned, unsigned, unsigned) { return nullptr; }
/* VitaUnitCulled is in renderer_3ds.cpp. */
/* VitaBlockUnshadowed too. */
void VitaBlendList(float (*)[4], const float (*)[4], int, const float (*)[4], const float (*)[4], int) {}
/* VitaDrawFlames and VitaDrawParticles are in renderer_3ds.cpp. */
int VitaDrawResidentLit(unsigned, unsigned, unsigned, unsigned, unsigned, const VitaLightSetup *,
                        const sceGsTex0 *, const float *, const void *, const float *) { return 0; }
void PortPackFence(void); /* miopan_graph3d.cpp */
void PortPackFenceLoose(void);
void VitaMeshFence(void) { PortPackFence(); }
/* Clothes, faces, and unloading change models between their draws. */
void VitaMeshModel(int begin) { if (!begin) PortPackFenceLoose(); }
/* VitaMotionRead and VitaTouchDragTake are in main_3ds.cpp. */
extern "C" void VitaIniRead(const char *) {}
extern "C" void VitaIniAppend(const char *) {}

/* ---- where the time goes ------------------------------------------------- */
static unsigned long long s_phase[MIOPAN_PROFILE_PHASE_COUNT];
uint64_t VitaPerfNow(void) { return (uint64_t)(svcGetSystemTick() / 268); }
void VitaPerfAreaAdd(int, uint64_t) {}
void VitaPerfWrite(void) {}
extern "C" {
uint64_t MioPan_ProfilerNow(void) { return svcGetSystemTick(); }
/* The parts timed per shape are timed in one picture of sixteen: reading the
 * clock is a system call, and thousands of them a picture cost real time. */
static bool Fine(int p)
{
    return p == MIOPAN_PROFILE_MESH_CPU || p == MIOPAN_PROFILE_MESH_LIGHTING ||
           p == MIOPAN_PROFILE_MESH_SKINNING || p == MIOPAN_PROFILE_TEXTURE_MISS ||
           p == MIOPAN_PROFILE_RENDERER_RECORD;
}
static bool s_fine;
static unsigned s_fine_frames;
uint64_t MioPan_ProfilerBeginPhase(MioPanProfilePhase p) { return Fine(p) && !s_fine ? 0 : svcGetSystemTick(); }
void MioPan_ProfilerEndPhase(MioPanProfilePhase p, uint64_t start) { s_phase[p] += svcGetSystemTick() - start; }
void MioPan_ProfilerAddCounter(MioPanProfilerCounter, uint64_t) {}
void MioPan_ProfilerRecordVblankPacing(uint64_t, int, int, int) {}
}

static unsigned long long s_began, s_work, s_worst, s_window_start;
static unsigned s_steps, s_frames;
static unsigned long long s_d3, s_d2, s_v3, s_texbytes;

void PortStepBegins(unsigned long long t) { s_began = t; }
void PortStepEnds(unsigned long long t)
{
    if (!s_began) return;
    unsigned long long d = t - s_began;
    s_work += d; s_steps++;
    if (d > s_worst) s_worst = d;
}
void VitaPerfFrameEnd(const VitaFrameCounts &c)
{
    s_fine_frames += s_fine; s_fine = (s_frames & 15) == 7;
    s_frames++; s_d3 += c.draws3d; s_d2 += c.draws2d; s_v3 += c.vertices3d; s_texbytes += c.tex_upload_bytes;
}

int PortBeatChanges(void);
extern volatile uint32_t PortMixBusy; /* sdk/iop_voice.cpp */
/* Every 10 s: one summary in the log. */
void VitaHarnessFrame(void)
{
    unsigned long long now = svcGetSystemTick();
    static unsigned long long t0;
    if (!t0) { t0 = now; s_window_start = now; }
    if ((now - s_window_start) / TICKS_PER_MS < 10000) return;
    double secs = (now - s_window_start) / TICKS_PER_MS / 1000.0;
    int total = (int)((now - t0) / TICKS_PER_MS / 1000.0);
    const float speed = (float)(s_frames / secs);
    VitaLog("t=%ds frames=%.1f/s steps=%u (%.1f/s)", total, speed, s_steps, s_steps / secs);
    VitaLog(" picture rhythm changes: %d", PortBeatChanges());
    if (s_steps)
        VitaLog(" work ms: avg %.1f worst %.1f", s_work / TICKS_PER_MS / s_steps, s_worst / TICKS_PER_MS);
    {
        static uint32_t mixed;
        const uint32_t m = PortMixBusy;
        VitaLog(" sound mixer: %.1f%% of a core", (double)(m - mixed) * 64.0 * 100.0 / (double)(now - s_window_start));
        mixed = m;
    }
    if (s_frames) {
        VitaLog(" per frame: 3d=%u 2d=%u vtx=%u", (unsigned)(s_d3 / s_frames), (unsigned)(s_d2 / s_frames),
                (unsigned)(s_v3 / s_frames));
        VitaLog(" tex KB/frame=%u", (unsigned)(s_texbytes / s_frames / 1024));
        float chip_ms, command_peak;
        uint32_t chip_wait, busy, waited;
        GfxTakeStats(&chip_ms, &command_peak, &chip_wait);
        DrawCoreTakeStats(&busy, &waited);
        { const unsigned off = __atomic_exchange_n(&g_no_mist[0], 0u, __ATOMIC_RELAXED),
            none = __atomic_exchange_n(&g_no_mist[1], 0u, __ATOMIC_RELAXED);
            if (off + none != 0)
                VitaLog(" pieces without mist: %u off, %u set to none", off, none);
        }
        {
            extern unsigned g_shadow_pieces, g_shadow_drawn, g_shadow_all;
            const unsigned n = __atomic_exchange_n(&g_shadow_pieces, 0u, __ATOMIC_RELAXED);
            const unsigned drawn = __atomic_exchange_n(&g_shadow_drawn, 0u, __ATOMIC_RELAXED);
            const unsigned all = __atomic_exchange_n(&g_shadow_all, 0u, __ATOMIC_RELAXED);
            if (n) VitaLog(" shadows: %u pieces a picture, %u of their %u triangles", n / s_frames, drawn / s_frames, all / s_frames);
        }
        {
            extern unsigned g_sent, g_tris;
            VitaLog(" the chip got: %u draws, %u triangles, ways %d", __atomic_exchange_n(&g_sent, 0u, __ATOMIC_RELAXED) / s_frames,
                    __atomic_exchange_n(&g_tris, 0u, __ATOMIC_RELAXED) / s_frames, GfxFast());
        }
        VitaLog(" chip drawing: %.1f ms/frame, commands %d%% full", chip_ms, (int)(command_peak * 100.0f));
        if (busy != 0) { /* drawing on the extra core */
            const double per = 64.0 / TICKS_PER_MS / s_frames;
            const double working = busy > chip_wait ? (busy - chip_wait) * per : 0.0;
            VitaLog(" drawing core: %.1f ms/frame working, %.1f waiting for the chip", working, chip_wait * per);
            VitaLog(" game core waited for the drawing core: %.1f ms/frame", waited * per);
            {
                static uint32_t was_busy, was_waited;
                const uint32_t b = ShapeBusy(), w = ShapeWaited();
                VitaLog(" fourth core shaping: %.1f ms/frame, game core waited for it: %.1f", (b - was_busy) * per, (w - was_waited) * per);
                was_busy = b;
                was_waited = w;
            }
        }
        for (int i = 0; i < MIOPAN_PROFILE_PHASE_COUNT; i++) {
            const unsigned over = Fine(i) ? s_fine_frames : s_frames;
            double ms = over ? s_phase[i] / TICKS_PER_MS / over : 0.0;
            if (ms >= 0.5) VitaLog(" phase %d: %.1f ms", i, ms);
        }
    }
    VitaLogMemory("now");
    memset(s_phase, 0, sizeof s_phase);
    s_window_start = now; s_work = s_worst = 0; s_steps = s_frames = s_fine_frames = 0;
    s_d3 = s_d2 = s_v3 = s_texbytes = 0;
}


