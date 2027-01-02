/* See gfx_3ds.h. */
#include "gfx_3ds.h"
#include "draw_core_3ds.h"
#include "shape_core_3ds.h"
#include "present_3ds.h"

#include <3ds.h>
#include <citro3d.h>
#include <stddef.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <vector>
#include <stdio.h>

#include "mesh_lit_shbin.h"
#include "mesh_quick_shbin.h"
#include "mesh_shbin.h"
#include "quad_shbin.h"
#include "shadow_shbin.h"

extern void VitaLog(const char *fmt, ...);
extern "C" void C3D_WaitLastFrame(void); /* renderqueue_3ds.c */

unsigned long long g_chip_since; /* when the wait for the chip began, or 0: the watchdog looks */
unsigned g_shadow_pieces, g_shadow_drawn, g_shadow_all; /* pieces; triangles drawn, and in all of those pieces */
unsigned g_sent, g_noted, g_tris; /* since they were last set to none */
unsigned g_sent_all, g_tris_all;
uint32_t g_chip_idle_all;
int      g_shadow_whole; /* the bench: every group, to compare with */
static unsigned s_shadow_drawn, s_shadow_all; /* pieces of a room drawn again for a shadow; the log empties it */
unsigned g_no_mist[2]; /* 3D pieces drawn with the mist off; and with it set to none */
#ifndef PORT_CULL
#define PORT_CULL GPU_CULL_BACK_CCW
#endif

namespace
{
constexpr int      kMaxVerts = 24 * 1024;     /* 2D, per frame */
constexpr uint32_t kRingBytes = 1536 * 1024; /* 3D, per frame */

struct State
{
    GfxTex            *tex;
    bool               repeat_u, repeat_v;
    unsigned long long alpha, test, scissor;
    int                depth;
};

bool              s_ready, s_in_frame;
C3D_RenderTarget *s_target;              /* this picture's */
C3D_RenderTarget *s_targets[2];          /* 400 and 800 columns */
int               s_wide;                /* the drawing side's: which of the two */
int               s_wide_wanted;         /* the game side's */
constexpr u32     kOutput = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) |
                        GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                        GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
                        GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);
DVLB_s           *s_dvlb;
shaderProgram_s   s_program;
int               s_projection_loc;
C3D_Mtx           s_projection;
GfxVtx           *s_verts[2];
int               s_buffer, s_used, s_first;
State             s_next, s_batch;
int               s_dropped;

/* 3D */
DVLB_s         *s_mesh_dvlb;
shaderProgram_s s_mesh_program;
int             s_mvp_loc, s_fog_loc;
DVLB_s         *s_lit_dvlb;
shaderProgram_s s_lit_program;
int             s_world_loc, s_lights_loc, s_spot_loc, s_point_loc;
GfxLights       s_lights;
bool            s_lit, s_mode_lit, s_lights_dirty, s_last_world_unset = true;
C3D_Tex         s_ramp; /* texel x = x: turns the fog amount into a blend factor */
uint8_t        *s_ring[2];
bool            s_mode_3d, s_camera;
float           s_view_projection[16];
bool            s_fog_on;
float           s_fog[4];
uint32_t        s_fog_colour;
unsigned long long s_depth_test;
bool            s_depth_write = true;

struct Static
{
    GfxStaticVtx                  *vertices; /* linear */
    uint16_t                      *indices;  /* linear */
    int8_t                        *normals;  /* linear, 4 per vertex */
    int                            vertex_count, index_count;
    std::map<int, int>             rebased;  /* first index -> amount taken off */
    struct Group { float mid[3], half[3]; };
    std::map<std::pair<int, int>, std::vector<Group>> groups; /* first index, count -> boxes, for the shadows */
};
constexpr int kGroup = 48; /* indices: 16 triangles */
/* Speed ideas, each with its own switch (GFX_JOIN, GFX_CULL, GFX_LIGHT): what the
 * next picture is to use, the picture the game notes, and the one being drawn. */
int           s_fast_wanted = GFX_JOIN | GFX_LIGHT; /* GFX_CULL cost the processor more than it saved the chip (test 49) */
int           g_fast, s_fast;
constexpr int kRoomIdx = 64 * 1024;
uint16_t     *s_room_idx[2]; /* the rooms' indices of a picture, one behind the other */
int           s_room_idx_used;
/* What a shadow is laid on, cut to its own square: three to a triangle. */
struct CutVtx { float x, y, z; int8_t n[4]; };
constexpr int kCut = 6 * 1024;
CutVtx       *s_cut[2];
int           s_cut_used, s_casts;
unsigned      s_sent, s_noted, s_tris; /* draws the chip is given, draws asked for, triangles */
std::map<unsigned, Static> s_static;
/* Memory let go of since the last frame was handed over, and before that: the
 * chip may still be drawing from either until it has finished two hand-overs. */
std::vector<void *>        s_retired, s_retired_before;
bool                       s_waited;
float                      s_chip_ms, s_cmd_peak, s_last_chip_ms;
int                        s_chip_frames;
unsigned                   s_next_static;
LightLock                  s_static_lock; /* the map: filled by one core, emptied by the other */

/* The s_ variables above belong to whichever core draws.  These g_ ones belong
 * to the game thread, which may be a frame ahead. */
bool       g_rec, g_camera, g_3d, g_lights_known, g_core_wanted = true;
uint32_t   g_frame = 1, g_used, g_ring_used, g_end_mark;
int        g_buffer;
GfxLights  g_lights;

/* What this core wrote for the chip, pushed out of this core's own cache. */
void Clean(const void *p, uint32_t bytes)
{
    /* Asking the graphics service too did the same flush again, at the price of
     * a round trip to another process. The end of each frame still flushes all
     * of linear memory (port/renderqueue_3ds.c). */
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)p, bytes);
}

bool SameState(const State &a, const State &b)
{
    return a.tex == b.tex && a.repeat_u == b.repeat_u && a.repeat_v == b.repeat_v &&
           a.alpha == b.alpha && a.test == b.test && a.scissor == b.scissor && a.depth == b.depth;
}

/* What the chip was last told for a 3D draw. */
struct Last3D
{
    bool               valid;
    GfxTex            *tex;
    unsigned long long alpha, test, scissor, depth_test;
    bool               depth_write, fog_on, has_world;
    uint32_t           fog_colour;
    float              fog[4], world[16], view_projection[16];
} s_last;

/* Not values the PS2 can ask for: screen + screen * colour, and
 * screen + screen * (1 - screen), which doubles the dark and never clips. */
constexpr unsigned long long kBrightenBlend = ~0ull;
constexpr unsigned long long kLiftBlend = ~1ull;

/* Screen + screen * amount: the film grain (0x41) and the brightening layers (0x49). */
bool Multiplies(unsigned long long reg)
{
    return reg != kBrightenBlend && reg != kLiftBlend && (reg & 3) == 1 && ((reg >> 2) & 3) != 1 &&
           ((reg >> 6) & 3) == 1 && ((reg >> 4) & 3) != 1;
}

void ApplyBlend(unsigned long long reg)
{
    if (reg == kBrightenBlend)
    {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_DST_COLOR, GPU_ONE, GPU_ZERO, GPU_ONE);
        return;
    }
    if (reg == kLiftBlend) /* drawn in white */
    {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_DST_COLOR, GPU_ONE_MINUS_DST_COLOR,
                       GPU_ZERO, GPU_ONE);
        return;
    }
    /* (A - B) * C + D.  A, B, D: 0 source, 1 destination, 2/3 nothing.
     * C: source alpha, destination alpha, or the fixed value. */
    int a = (int)(reg & 3), b = (int)((reg >> 2) & 3);
    int c = (int)((reg >> 4) & 3), d = (int)((reg >> 6) & 3);
    int fix = (int)((reg >> 32) & 0xff);
    a = a == 3 ? 2 : a;
    b = b == 3 ? 2 : b;
    d = d == 3 ? 2 : d;

    GPU_BLENDFACTOR f = GPU_SRC_ALPHA, inv = GPU_ONE_MINUS_SRC_ALPHA;
    if (c != 0)
    {
        if (c == 1)
        {
            fix = 128; /* the screen keeps no usable alpha */
        }
        const int k = fix * 255 / 128;
        C3D_BlendingColor((u32)(k > 255 ? 255 : k) << 24);
        f = GPU_CONSTANT_ALPHA;
        inv = GPU_ONE_MINUS_CONSTANT_ALPHA;
    }

    GPU_BLENDEQUATION eq = GPU_BLEND_ADD;
    GPU_BLENDFACTOR   src = GPU_SRC_ALPHA, dst = GPU_ONE_MINUS_SRC_ALPHA;
    if (a == b)
    {
        src = d == 0 ? GPU_ONE : GPU_ZERO;
        dst = d == 1 ? GPU_ONE : GPU_ZERO;
    }
    else if (a == 0 && b == 1 && d == 1) { src = f; dst = inv; }
    else if (a == 0 && b == 2 && d == 1) { src = f; dst = GPU_ONE; }
    else if (a == 2 && b == 0 && d == 1) { eq = GPU_BLEND_REVERSE_SUBTRACT; src = f; dst = GPU_ONE; }
    else if (a == 0 && b == 1 && d == 2) { eq = GPU_BLEND_SUBTRACT; src = f; dst = f; }
    else if (a == 2 && b == 1 && d == 1) { src = GPU_ZERO; dst = inv; }
    else if (a == 0 && b == 2 && d == 2) { src = f; dst = GPU_ZERO; }
    /* The screen made brighter by its own colour times the amount: Flush() puts
     * the amount in the drawn colour (Multiplies()).  With b == 0 the PS2 also
     * takes off a little of the drawn colour; only the film grain does that, with
     * a nearly black picture (about 1 step in 255), so it is left out. */
    else if (Multiplies(reg)) { src = GPU_DST_COLOR; dst = GPU_ONE; }
    C3D_AlphaBlend(eq, eq, src, dst, src, dst);
}

void ApplyAlphaTest(unsigned long long test)
{
    const int atst = (int)((test >> 1) & 7);
    const int ref = (int)((test >> 4) & 0xff) * 255 / 128;
    if ((test & 1) != 0 && ((test >> 12) & 1) != 0 && (atst == 6 || (atst == 5 && ref > 0)))
    {
        /* Dots that fail still leave colour but no depth (leaves).  In one go: the
         * ones that show nothing are left out, so they hide nothing either. */
        C3D_AlphaTest(true, GPU_GREATER, 0);
        return;
    }
    const bool on = (test & 1) != 0 && ((test >> 12) & 3) == 0 && (atst == 5 || atst == 6);
    C3D_AlphaTest(on, atst == 6 ? GPU_GREATER : GPU_GEQUAL, ref > 255 ? 255 : ref);
}

void ApplyScissor(unsigned long long reg)
{
    /* Whole picture unless the game narrows it: nothing spills into the bars. */
    int x0 = 40, x1 = 360, y0 = 0, y1 = 240;
    if (reg != 0)
    {
        const int gx0 = (int)(reg & 0x7ff), gx1 = (int)((reg >> 16) & 0x7ff);
        const int gy0 = (int)((reg >> 32) & 0x7ff), gy1 = (int)((reg >> 48) & 0x7ff);
        x0 = 40 + gx0 / 2;
        x1 = 40 + (gx1 + 1) / 2;
        y0 = gy0 * 240 / 448;
        y1 = ((gy1 + 1) * 240 + 447) / 448;
        x0 = x0 < 40 ? 40 : x0;
        x1 = x1 > 360 ? 360 : x1;
        y1 = y1 > 240 ? 240 : y1;
        if (x1 <= x0 || y1 <= y0)
        {
            x0 = x1 = y0 = y1 = 0;
        }
    }
    /* The screen is stored turned on its side.  All else is in screen
     * fractions and needs nothing for the 800-wide picture; this is in dots. */
    const int f = s_wide ? 2 : 1;
    C3D_SetScissor(GPU_SCISSOR_NORMAL, 240 - y1, f * (400 - x1), 240 - y0, f * (400 - x0));
}

void Use2D()
{
    C3D_BindProgram(&s_program);
    C3D_AttrInfo *attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 2);
    AttrInfo_AddLoader(attr, 2, GPU_UNSIGNED_BYTE, 4);
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, s_verts[s_buffer], sizeof(GfxVtx), 3, 0x210);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_projection_loc, &s_projection);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_TexEnvInit(C3D_GetTexEnv(1));
    s_mode_3d = false;
    s_last.valid = false;
}

int      s_tex16 = 1;
/* Whole textures with smaller copies.  Off, the chip is told to use the
 * half-size copy only, which is what every texture was before. */
bool     s_room_for_full;
constexpr uint32_t kKeepFree = 7 * 1024 * 1024; /* below this, new ones are halved */
int      s_sharp = 2, s_sharp_wanted = 2;       /* the drawing core's; the game's */
C3D_Tex  s_bound;
void     BindTex(C3D_Tex *tex, int levels)
{
    C3D_Tex b = *tex;
    /* The chip goes by the coarser of the two ways across a surface, so one seen
     * at a slant gets a copy far too small: never past the quarter-size one.
     * One copy at a time, not a mix of two, which costs twice the reading. */
    if (levels > 0 && s_sharp == 0)
    {
        b.minLevel = b.maxLevel = 1;
    }
    else if (levels > 0)
    {
        b.minLevel = 0;
        b.maxLevel = levels < 2 ? levels : 2;
        C3D_TexSetLodBias(&b, (s_wide ? -0.5f : 0.0f) - (s_sharp == 2 ? 0.5f : 0.0f));
    }
    s_bound = b; /* citro3d keeps the address until it draws */
    C3D_TexBind(0, &s_bound);
}
int      s_dump_asked, s_dumping, s_dump_lines;
unsigned s_tex_said;

/* One line for one batch of flat triangles. */
void DumpBatch(int count)
{
    if (s_dump_lines >= 250)
    {
        return;
    }
    s_dump_lines++;
    const GfxVtx *v = s_verts[s_buffer] + s_first;
    float x0 = v->x, x1 = v->x, y0 = v->y, y1 = v->y, u0 = v->u, u1 = v->u, w0 = v->v, w1 = v->v;
    for (int i = 1; i < count; i++)
    {
        x0 = v[i].x < x0 ? v[i].x : x0, x1 = v[i].x > x1 ? v[i].x : x1;
        y0 = v[i].y < y0 ? v[i].y : y0, y1 = v[i].y > y1 ? v[i].y : y1;
        u0 = v[i].u < u0 ? v[i].u : u0, u1 = v[i].u > u1 ? v[i].u : u1;
        w0 = v[i].v < w0 ? v[i].v : w0, w1 = v[i].v > w1 ? v[i].v : w1;
    }
    const GfxTex *t = s_batch.tex;
    VitaLog("draw %d tex %ux%u %08x k%d xy %d,%d-%d,%d uv %d,%d-%d,%d col %02x%02x%02x%02x a %llx t %llx",
            count, t ? t->w : 0, t ? t->h : 0, t ? (unsigned)t->crc : 0, t ? t->kind : 0,
            (int)x0, (int)y0, (int)x1, (int)y1, (int)(u0 * 1000), (int)(w0 * 1000),
            (int)(u1 * 1000), (int)(w1 * 1000), v->r, v->g, v->b, v->a,
            (unsigned long long)s_batch.alpha, (unsigned long long)s_batch.test);
}

/* ---- a whole picture to a file, to be looked at elsewhere (GfxSavePicture) ---- */
struct SavedDraw
{
    uint32_t           kind; /* 0 flat, 1 mesh, 2 room shape */
    int32_t            tex, vertices, indices;
    State              state;
    int32_t            fog_on;
    float              fog[4];
    uint32_t           fog_colour;
    int32_t            lit, depth_write, has_world;
    unsigned long long depth_test;
    float              world[16], view_projection[16];
    GfxLights          lights;
};
struct SavedParts { const void *v, *idx, *normals, *colours; uint32_t stride; };
std::vector<SavedDraw>  s_saved;
std::vector<SavedParts> s_saved_parts;
std::vector<GfxTex *>   s_saved_tex;
int s_save_asked, s_saving, s_save_done; /* done: the number of the last file, or -1 */

void SaveDraw(uint32_t kind, GfxTex *t, const State &state, const float *world, const void *v,
              uint32_t stride, int vertices, const uint16_t *idx, int indices, const void *normals,
              const void *colours)
{
    SavedDraw d = {};
    d.kind = kind;
    d.tex = -1;
    if (t != nullptr)
    {
        size_t i = 0;
        while (i < s_saved_tex.size() && s_saved_tex[i] != t) i++;
        if (i == s_saved_tex.size()) s_saved_tex.push_back(t);
        d.tex = (int32_t)i;
    }
    if (vertices < 0) /* as many as the numbers reach */
    {
        for (int i = 0; i < indices; i++) vertices = idx[i] + 1 > vertices ? idx[i] + 1 : vertices;
    }
    d.vertices = vertices;
    d.indices = indices;
    d.state = state;
    d.state.tex = nullptr;
    d.fog_on = s_fog_on;
    memcpy(d.fog, s_fog, sizeof(s_fog));
    d.fog_colour = s_fog_colour;
    d.lit = s_lit;
    d.depth_write = s_depth_write;
    d.depth_test = s_depth_test;
    d.has_world = world != nullptr;
    if (world != nullptr) memcpy(d.world, world, sizeof(d.world));
    memcpy(d.view_projection, s_view_projection, sizeof(d.view_projection));
    d.lights = s_lights;
    s_saved.push_back(d);
    s_saved_parts.push_back({v, idx, normals, colours, stride});
}

void SaveWrite()
{
    static int number;
    char path[64];
    number = number % 9 + 1;
    snprintf(path, sizeof path, "sdmc:/fatalframe2/picture%d.bin", number);
    FILE *f = fopen(path, "wb");
    if (f == nullptr)
    {
        s_save_done = -1;
        return;
    }
    static char buffer[65536];
    setvbuf(f, buffer, _IOFBF, sizeof buffer);
    bool ok = true;
    const auto put = [&](const void *p, size_t n) { ok = ok && (n == 0 || fwrite(p, 1, n, f) == n); };
    const uint32_t head[6] = {0x31504646, (uint32_t)s_wide, (uint32_t)s_saved.size(),
                              (uint32_t)s_saved_tex.size(), sizeof(SavedDraw), sizeof(GfxLights)};
    put(head, sizeof head);
    for (size_t i = 0; i < s_saved.size(); i++)
    {
        const SavedDraw &d = s_saved[i];
        const SavedParts &p = s_saved_parts[i];
        const uint32_t has[3] = {p.stride, p.normals != nullptr, p.colours != nullptr};
        put(&d, sizeof d);
        put(has, sizeof has);
        put(p.v, (size_t)p.stride * d.vertices);
        put(p.idx, (size_t)d.indices * 2);
        if (p.normals) put(p.normals, (size_t)d.vertices * 4);
        if (p.colours) put(p.colours, (size_t)d.vertices * 4);
    }
    for (GfxTex *t : s_saved_tex)
    {
        const C3D_Tex *c = (const C3D_Tex *)t->tex;
        const bool there = t->screen == 0;
        const uint32_t about[8] = {c->width, c->height, (uint32_t)c->fmt, there ? (uint32_t)c->size : 0u,
                                   t->crc, t->kind, t->levels, t->screen};
        put(about, sizeof about);
        if (there) put(c->data, c->size);
    }
    ok = fclose(f) == 0 && ok;
    VitaLog("picture saved: %s, %u draws, %u textures%s", path, (unsigned)s_saved.size(),
            (unsigned)s_saved_tex.size(), ok ? "" : ", NOT COMPLETE (card full?)");
    s_save_done = ok ? number : -1;
    s_saved.clear();
    s_saved_parts.clear();
    s_saved_tex.clear();
}

void Flush()
{
    const int count = s_used - s_first;
    if (count <= 0)
    {
        return;
    }
    if (s_mode_3d)
    {
        Use2D();
    }
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    if (s_batch.tex != nullptr)
    {
        C3D_Tex *tex = (C3D_Tex *)s_batch.tex->tex;
        C3D_TexSetWrap(tex, s_batch.repeat_u ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
                       s_batch.repeat_v ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
        BindTex(tex, s_batch.tex->levels);
        C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
        C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2); /* 128 means "unchanged" */
        if (s_batch.tex->screen)
        {
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
        }
    }
    else
    {
        C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    }
    const bool multiplies = Multiplies(s_batch.alpha);
    if (multiplies)
    {
        C3D_TexEnv *amount = C3D_GetTexEnv(1);
        const int fix = (int)((s_batch.alpha >> 32) & 0xff) * 255 / 128;
        const bool own = ((s_batch.alpha >> 4) & 3) == 0;
        C3D_TexEnvInit(amount);
        C3D_TexEnvSrc(amount, C3D_RGB, own ? GPU_PREVIOUS : GPU_CONSTANT, GPU_PREVIOUS, GPU_PREVIOUS);
        C3D_TexEnvOpRgb(amount, GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
        C3D_TexEnvFunc(amount, C3D_RGB, GPU_REPLACE);
        C3D_TexEnvColor(amount, (u32)(fix > 255 ? 255 : fix) << 24);
    }
    ApplyBlend(s_batch.alpha);
    ApplyAlphaTest(s_batch.test);
    ApplyScissor(s_batch.scissor);
    C3D_DepthTest(s_batch.depth != 0, s_batch.depth != 0 ? GPU_GEQUAL : GPU_ALWAYS,
                  s_batch.depth == 2 ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
    if (s_dumping)
    {
        DumpBatch(count);
    }
    if (s_saving)
    {
        SaveDraw(0, s_batch.tex, s_batch, nullptr, s_verts[s_buffer] + s_first, sizeof(GfxVtx), count,
                 nullptr, 0, nullptr, nullptr);
    }
    C3D_DrawArrays(GPU_TRIANGLES, s_first, count);
    if (multiplies)
    {
        C3D_TexEnvInit(C3D_GetTexEnv(1));
    }
    s_first = s_used;
}

void ToClip(float *m, const float *world, const float *vp);
void SendMvp(int at, const float *m);
void ShadowInit();
extern bool s_shadow_mode;

/* A shadow leaves nothing as it was: its program's numbers lie where the lights'
 * and the matrices' do, and left as they are, the characters come out solid black. */
void LeaveShadows()
{
    C3D_StencilTest(false, GPU_ALWAYS, 0, 0xff, 0);
    C3D_TexBind(0, nullptr);
    Use2D();
    s_lights_dirty = true;
    s_last_world_unset = true;
    s_shadow_mode = false;
}

DVLB_s         *s_quick_dvlb;
shaderProgram_s s_quick_program;
bool            s_quick;
int             s_spots_loc[3], s_qpoint_loc, s_near_loc;
bool Coloured(int diffuse, int specular)
{
    const float *a = s_lights.reg[diffuse], *b = s_lights.reg[specular];
    return a[0] != 0.0f || a[1] != 0.0f || a[2] != 0.0f || b[0] != 0.0f || b[1] != 0.0f || b[2] != 0.0f;
}

/* ---- joining draws -------------------------------------------------------
 * Every draw costs the chip time of its own, whatever is in it (CitroGX, chapter
 * 10).  Shapes that follow each other with nothing changed in between, and whose
 * vertices and indices lie one behind the other, are one draw: the number of
 * indices in the command already written is raised, and nothing is added. */
struct
{
    u32            *count; /* that number, in the command buffer */
    u32            *buffer, end;
    const void     *v, *second; /* normals, or a room's colours */
    const uint16_t *next;
    bool            cast;
} s_join;

bool Joins(bool cast, const void *v, const void *second, const uint16_t *idx, int count)
{
    if ((s_fast & GFX_JOIN) == 0 || s_join.count == nullptr || s_join.cast != cast || s_saving ||
        gpuCmdBuf != s_join.buffer || gpuCmdBufOffset != s_join.end || v != s_join.v ||
        second != s_join.second || idx != s_join.next)
    {
        return false;
    }
    *s_join.count += (u32)count;
    s_join.next = idx + count;
    return true;
}
void DrawIndexed(bool cast, const void *v, const void *second, const uint16_t *idx, int count)
{
    C3D_DrawElements(GPU_TRIANGLES, count, C3D_UNSIGNED_SHORT, idx);
    s_sent++;
    s_join = {nullptr, gpuCmdBuf, gpuCmdBufOffset, v, second, idx + count, cast};
    for (u32 at = gpuCmdBufOffset; at > 1 && at + 64 > gpuCmdBufOffset; at--)
    {
        if (gpuCmdBuf[at - 1] == GPUCMD_HEADER(0, 0xF, GPUREG_NUMVERTICES) && gpuCmdBuf[at - 2] == (u32)count)
        {
            s_join.count = &gpuCmdBuf[at - 2];
            break;
        }
    }
}
/* Would Begin3D() change nothing at all? */
bool Same3D(GfxTex *t, const float *world)
{
    if (s_fast & GFX_NO_MIST) return false; /* measuring */
    if (s_fast & GFX_NO_TEX) t = nullptr;  /* as Begin3D() does, so that as many are joined */
    const bool depth_write = s_depth_write && (s_next.alpha & 0xcf) != 0x48;
    return s_last.valid && s_mode_3d && !s_shadow_mode && s_first == s_used && s_mode_lit == s_lit &&
           (!s_lit || (!s_lights_dirty && !s_last_world_unset)) && s_last.tex == t &&
           s_last.has_world == (world != nullptr) &&
           (world == nullptr || memcmp(s_last.world, world, sizeof(s_last.world)) == 0) &&
           memcmp(s_last.view_projection, s_view_projection, sizeof(s_view_projection)) == 0 &&
           s_last.fog_on == s_fog_on &&
           (!s_fog_on || (s_last.fog_colour == s_fog_colour && memcmp(s_last.fog, s_fog, sizeof(s_fog)) == 0)) &&
           s_last.alpha == s_next.alpha && s_last.test == s_next.test && s_last.scissor == s_next.scissor &&
           s_last.depth_test == s_depth_test && s_last.depth_write == depth_write;
}

/* Boxes round every sixteen triangles of a piece.  Made once, when first asked for. */
const std::vector<Static::Group> &Groups(Static &s, int first_vertex, int first_index, int index_count)
{
    std::vector<Static::Group> &g = s.groups[{first_index, index_count}];
    if (g.empty())
    {
        g.resize((index_count + kGroup - 1) / kGroup);
        for (size_t i = 0; i < g.size(); i++)
        {
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            const int from = (int)i * kGroup, to = std::min(from + kGroup, index_count);
            for (int k = from; k < to; k++)
            {
                const GfxStaticVtx &v = s.vertices[first_vertex + s.indices[first_index + k]];
                const float p[3] = {v.x, v.y, v.z};
                for (int a = 0; a < 3; a++) { lo[a] = std::min(lo[a], p[a]); hi[a] = std::max(hi[a], p[a]); }
            }
            for (int a = 0; a < 3; a++) { g[i].mid[a] = (lo[a] + hi[a]) * 0.5f; g[i].half[a] = (hi[a] - lo[a]) * 0.5f; }
        }
    }
    return g;
}
/* Everything a 3D draw needs but its buffers. */
void Begin3D(GfxTex *t, const float *world)
{
    Flush();
    const bool mist = s_fog_on;
    if (s_fast & GFX_NO_TEX) t = nullptr;
    if (s_fast & GFX_NO_MIST) s_fog_on = false;
    if (s_shadow_mode)
    {
        LeaveShadows();
    }
    if (!s_mode_3d || s_mode_lit != s_lit)
    {
        const bool quick = (s_fast & GFX_LIGHT) != 0;
        C3D_BindProgram(!s_lit ? &s_mesh_program : quick ? &s_quick_program : &s_lit_program);
        if (s_lit)
        {
            /* The other program may have had these, and keeps some of them turned. */
            s_lights_dirty = s_lights_dirty || s_quick != quick;
            s_quick = quick;
        }
        C3D_AttrInfo *attr = C3D_GetAttrInfo();
        AttrInfo_Init(attr);
        AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
        AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 2);
        AttrInfo_AddLoader(attr, 2, GPU_UNSIGNED_BYTE, 4);
        if (s_lit)
        {
            AttrInfo_AddLoader(attr, 3, GPU_BYTE, 4);
        }
        C3D_TexBind(1, &s_ramp);
        /* Shapes are one-sided, as the PS2's vector unit drew them: the backs of
         * the next room's walls are unlit, and showed through as black pieces. */
        C3D_CullFace(PORT_CULL);
        s_mode_3d = true;
        s_mode_lit = s_lit;
    }
    if (s_lit)
    {
        if (s_lights_dirty)
        {
            for (int i = 0; i < GFX_LIGHT_REGS; i++)
            {
                const float *r = s_lights.reg[i];
                if (s_quick && i >= 7 && i < 13) /* the three lamps' reds together, greens, blues */
                {
                    const int from = i < 10 ? 7 : 10, k = i - from;
                    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_lights_loc + i, s_lights.reg[from][k],
                                  s_lights.reg[from + 1][k], s_lights.reg[from + 2][k], 0.0f);
                    continue;
                }
                C3D_FVUnifSet(GPU_VERTEX_SHADER, s_lights_loc + i, r[0], r[1], r[2], r[3]);
            }
            s_lights_dirty = false;
        }
        /* Every draw: binding a program can reset these. */
        if (s_quick) /* one by one: a lamp with no colour adds nothing */
        {
            for (int i = 0; i < 3; i++)
            {
                C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_spots_loc[i], s_lights.spot != 0 && Coloured(19 + i, 22 + i));
            }
            C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_qpoint_loc, s_lights.point != 0);
            C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_near_loc, s_lights.spot != 0 || s_lights.point != 0);
        }
        else
        {
            C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_spot_loc, s_lights.spot != 0);
            C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_point_loc, s_lights.point != 0);
        }
    }

    const bool all = !s_last.valid;
    const bool moved = all || s_last.has_world != (world != nullptr) ||
                       (world != nullptr && memcmp(s_last.world, world, sizeof(s_last.world)) != 0) ||
                       memcmp(s_last.view_projection, s_view_projection,
                              sizeof(s_view_projection)) != 0;
    if (moved)
    {
        float m[16];
        ToClip(m, world, s_view_projection);
        if (world != nullptr)
        {
            memcpy(s_last.world, world, sizeof(s_last.world));
        }
        s_last.has_world = world != nullptr;
        memcpy(s_last.view_projection, s_view_projection, sizeof(s_last.view_projection));
        SendMvp(s_mvp_loc, m);
    }
    if (s_lit && (moved || s_last_world_unset))
    {
        /* local->world by columns, for the lights. */
        for (int c = 0; c < 3; c++)
        {
            if (world != nullptr)
            {
                C3D_FVUnifSet(GPU_VERTEX_SHADER, s_world_loc + c, world[c], world[4 + c],
                              world[8 + c], world[12 + c]);
            }
            else
            {
                C3D_FVUnifSet(GPU_VERTEX_SHADER, s_world_loc + c, c == 0, c == 1, c == 2, 0);
            }
        }
        s_last_world_unset = false;
    }
    else if (!s_lit && moved)
    {
        s_last_world_unset = true;
    }

    const bool fog_changed = all || s_last.fog_on != s_fog_on ||
                             (s_fog_on && (s_last.fog_colour != s_fog_colour ||
                                           memcmp(s_last.fog, s_fog, sizeof(s_fog)) != 0));
    if (fog_changed)
    {
        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_fog_loc, s_fog_on ? s_fog[0] : 1.0f,
                      s_fog_on ? s_fog[1] : 1.0f, s_fog_on ? s_fog[2] : 1.0f,
                      s_fog_on ? s_fog[3] : 0.0f);
        C3D_TexEnv *env = C3D_GetTexEnv(1);
        C3D_TexEnvInit(env);
        if (s_fog_on)
        {
            C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, GPU_TEXTURE1);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_INTERPOLATE);
            C3D_TexEnvColor(env, s_fog_colour | 0xff000000);
        }
        s_last.fog_on = s_fog_on;
        s_last.fog_colour = s_fog_colour;
        memcpy(s_last.fog, s_fog, sizeof(s_fog));
    }

    if (all || s_last.tex != t)
    {
        C3D_TexEnv *env = C3D_GetTexEnv(0);
        C3D_TexEnvInit(env);
        if (t != nullptr)
        {
            C3D_Tex *tex = (C3D_Tex *)t->tex;
            C3D_TexSetWrap(tex, GPU_REPEAT, GPU_REPEAT);
            BindTex(tex, t->levels);
            C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
            C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
        }
        else
        {
            C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
            C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
        }
        s_last.tex = t;
    }

    if (all || s_last.alpha != s_next.alpha)
    {
        ApplyBlend(s_next.alpha);
        s_last.alpha = s_next.alpha;
    }
    if (all || s_last.test != s_next.test)
    {
        ApplyAlphaTest(s_next.test);
        s_last.test = s_next.test;
    }
    if (all || s_last.scissor != s_next.scissor)
    {
        ApplyScissor(s_next.scissor);
        if (s_fast & GFX_NO_DOTS) C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, 0, 8, 8);
        s_last.scissor = s_next.scissor;
    }

    if (!s_fog_on || (s_fog[2] == 1.0f && s_fog[3] == 0.0f))
    {
        __atomic_add_fetch(&g_no_mist[s_fog_on ? 1 : 0], 1u, __ATOMIC_RELAXED);
    }
    const unsigned long long test = s_depth_test;
    /* Glowing pieces (source + screen) are laid over what is there: they must
     * not hide what comes after them. */
    const bool depth_write = s_depth_write && (s_next.alpha & 0xcf) != 0x48;
    if (all || s_last.depth_test != test || s_last.depth_write != depth_write)
    {
        GPU_TESTFUNC func = GPU_GEQUAL;
        if (test != 0)
        {
            static const GPU_TESTFUNC funcs[4] = {GPU_NEVER, GPU_ALWAYS, GPU_GEQUAL, GPU_GREATER};
            func = ((test >> 16) & 1) != 0 ? funcs[(test >> 17) & 3] : GPU_ALWAYS;
        }
        C3D_DepthTest(true, func, depth_write ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
        s_last.depth_test = test;
        s_last.depth_write = depth_write;
    }
    s_fog_on = mist;
    s_last.valid = true;
}

inline uint32_t Morton(uint32_t x, uint32_t y)
{
    return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) |
           ((y & 4) << 3);
}
} // namespace

/* ---- shadows ------------------------------------------------------------
 * The method is CitroGX's (github.com/EstebanPdN/CitroGX, chapter 25, MIT
 * licence): the character's outline, seen from the light, in a small map in the
 * chip's own memory; then the room's pieces it can reach once more, darkened
 * where the map is covered.  No map of distances: one read a dot.
 * The game itself works out the light, its camera, and the pieces. */
extern "C" unsigned long long g_chip_from, g_chip_to; /* renderqueue_3ds.c */
namespace
{
/* The last times the game's core worked, written by it, read by the drawing core. */
struct { u64 from, to; } s_worked[8];
unsigned s_worked_at;
uint32_t s_shared; /* system ticks / 64 */
void     NoteShared()
{
    const u64 a = g_chip_from, b = g_chip_to;
    u64       both = 0;
    for (const auto &w : s_worked)
    {
        const u64 from = w.from > a ? w.from : a, to = w.to < b ? w.to : b;
        if (to > from) both += to - from;
    }
    if (both < (u64)SYSCLOCK_ARM11) __atomic_add_fetch(&s_shared, (uint32_t)(both >> 6), __ATOMIC_RELAXED);
}
} // namespace
void GfxCoreWorked(unsigned long long from, unsigned long long to)
{
    auto &w = s_worked[s_worked_at++ % 8];
    w.to = 0;
    w.from = from;
    w.to = to;
}
extern "C" unsigned long long g_p3d_to;
float GfxHandOverMs(void) { return (float)((double)(g_chip_to > g_p3d_to ? g_chip_to - g_p3d_to : 0) * 1000.0 / SYSCLOCK_ARM11); }
float GfxChipShared(void)
{
    static uint32_t was;
    const uint32_t  now = __atomic_load_n(&s_shared, __ATOMIC_RELAXED), d = now - was;
    was = now;
    return (float)(d * 64.0 * 1000.0 / SYSCLOCK_ARM11);
}
namespace
{
constexpr int     kMap = 128;
C3D_Tex           s_map_tex;
C3D_RenderTarget *s_map;
DVLB_s           *s_shadow_dvlb;
shaderProgram_s   s_shadow_program;
int               s_sh_mvp, s_sh_fog, s_sh_map, s_sh_edge, s_sh_sun;
GfxVtx           *s_map_wipe; /* one triangle over all of the map */
bool              s_casting, s_map_there, s_laying;
bool              s_shadow_mode;
int               s_casters;
float             s_map_vp[16], s_sh_plane[4], s_sh_light[3], s_sh_dark;
unsigned          s_shadow_pieces;

void ShadowInit()
{
    s_shadow_dvlb = DVLB_ParseFile((u32 *)shadow_shbin, sizeof(shadow_shbin));
    s_map_wipe = (GfxVtx *)linearAlloc(3 * sizeof(GfxVtx));
    if (s_shadow_dvlb == nullptr || s_map_wipe == nullptr ||
        !C3D_TexInitVRAM(&s_map_tex, kMap, kMap, GPU_RGBA8))
    {
        VitaLog("gfx: no room for shadows");
        return;
    }
    s_map = C3D_RenderTargetCreateFromTex(&s_map_tex, GPU_TEXFACE_2D, 0, -1);
    if (s_map == nullptr)
    {
        VitaLog("gfx: no shadow map");
        return;
    }
    C3D_TexSetFilter(&s_map_tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&s_map_tex, GPU_CLAMP_TO_BORDER, GPU_CLAMP_TO_BORDER);
    s_map_tex.border = 0;
    static const float at[3][2] = {{-1, -1}, {3, -1}, {-1, 3}};
    for (int i = 0; i < 3; i++)
    {
        s_map_wipe[i] = {at[i][0], at[i][1], 0.0f, 0.0f, 0.0f, 0, 0, 0, 0};
    }
    Clean(s_map_wipe, 3 * sizeof(GfxVtx));
    shaderProgramInit(&s_shadow_program);
    shaderProgramSetVsh(&s_shadow_program, &s_shadow_dvlb->DVLE[0]);
    shaderInstance_s *vs = s_shadow_program.vertexShader;
    s_sh_mvp = shaderInstanceGetUniformLocation(vs, "mvp");
    s_sh_fog = shaderInstanceGetUniformLocation(vs, "fog");
    s_sh_map = shaderInstanceGetUniformLocation(vs, "map");
    s_sh_edge = shaderInstanceGetUniformLocation(vs, "edge");
    s_sh_sun = shaderInstanceGetUniformLocation(vs, "sun");
}

/* local->world->clip, row vectors.  One place for it: a shadow's depth must come
 * out equal to that of the piece it lies on, to the last bit. */
void __attribute__((noinline)) ToClip(float *m, const float *world, const float *vp)
{
    if (world == nullptr)
    {
        memcpy(m, vp, 16 * sizeof(float));
        return;
    }
    for (int row = 0; row < 4; row++)
    {
        const float *a = world + row * 4;
        for (int col = 0; col < 4; col++)
        {
            m[row * 4 + col] = a[0] * vp[col] + a[1] * vp[4 + col] + a[2] * vp[8 + col] +
                               a[3] * vp[12 + col];
        }
    }
}
/* Turned screen (x' = y, y' = -x), 4:3 inside 5:3, and the chip's depth runs
 * near = -w, far = 0. */
void SendMvp(int at, const float *m)
{
    const float k = -320.0f / 400.0f;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, at + 0, m[1], m[5], m[9], m[13]);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, at + 1, k * m[0], k * m[4], k * m[8], k * m[12]);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, at + 2, -m[2], -m[6], -m[10], -m[14]);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, at + 3, m[3], m[7], m[11], m[15]);
}
} // namespace

bool GfxInit(void)
{
    static bool tried;
    if (tried)
    {
        return s_ready;
    }
    tried = true;
    /* A room is hundreds of small draws: room for their commands. */
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4))
    {
        VitaLog("gfx: C3D_Init failed");
        return false;
    }
    PresentInit();
    s_target = s_targets[0] = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    s_targets[1] = C3D_RenderTargetCreate(240, 800, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    s_dvlb = DVLB_ParseFile((u32 *)quad_shbin, sizeof(quad_shbin));
    s_verts[0] = (GfxVtx *)linearAlloc(kMaxVerts * sizeof(GfxVtx));
    s_verts[1] = (GfxVtx *)linearAlloc(kMaxVerts * sizeof(GfxVtx));
    if (s_target == nullptr || s_dvlb == nullptr || s_verts[0] == nullptr || s_verts[1] == nullptr)
    {
        VitaLog("gfx: no memory to start");
        return false;
    }
    C3D_RenderTargetSetOutput(s_target, GFX_TOP, GFX_LEFT, kOutput);
    shaderProgramInit(&s_program);
    shaderProgramSetVsh(&s_program, &s_dvlb->DVLE[0]);
    s_projection_loc = shaderInstanceGetUniformLocation(s_program.vertexShader, "projection");
    Mtx_OrthoTilt(&s_projection, 0.0f, 400.0f, 240.0f, 0.0f, 1.0f, -1.0f, true);
    s_mesh_dvlb = DVLB_ParseFile((u32 *)mesh_shbin, sizeof(mesh_shbin));
    s_ring[0] = (uint8_t *)linearAlloc(kRingBytes);
    s_ring[1] = (uint8_t *)linearAlloc(kRingBytes);
    if (s_mesh_dvlb == nullptr || s_ring[0] == nullptr || s_ring[1] == nullptr ||
        !C3D_TexInit(&s_ramp, 128, 8, GPU_L8))
    {
        VitaLog("gfx: no memory for 3D");
        return false;
    }
    shaderProgramInit(&s_mesh_program);
    shaderProgramSetVsh(&s_mesh_program, &s_mesh_dvlb->DVLE[0]);
    s_mvp_loc = shaderInstanceGetUniformLocation(s_mesh_program.vertexShader, "mvp");
    s_fog_loc = shaderInstanceGetUniformLocation(s_mesh_program.vertexShader, "fog");
    s_lit_dvlb = DVLB_ParseFile((u32 *)mesh_lit_shbin, sizeof(mesh_lit_shbin));
    if (s_lit_dvlb == nullptr)
    {
        VitaLog("gfx: no memory for lighting");
        return false;
    }
    shaderProgramInit(&s_lit_program);
    shaderProgramSetVsh(&s_lit_program, &s_lit_dvlb->DVLE[0]);
    {
        shaderInstance_s *vs = s_lit_program.vertexShader;
        s_world_loc = shaderInstanceGetUniformLocation(vs, "world");
        s_lights_loc = shaderInstanceGetUniformLocation(vs, "amb");
        s_spot_loc = shaderInstanceGetUniformLocation(vs, "spoton");
        s_point_loc = shaderInstanceGetUniformLocation(vs, "pointon");
        const int last = shaderInstanceGetUniformLocation(vs, "ptpar");
        if (shaderInstanceGetUniformLocation(vs, "mvp") != s_mvp_loc ||
            shaderInstanceGetUniformLocation(vs, "fog") != s_fog_loc ||
            last != s_lights_loc + GFX_LIGHT_REGS - 3)
        {
            VitaLog("gfx: lighting registers are not where expected (%d %d)", s_lights_loc, last);
        }
    }
    s_quick_dvlb = DVLB_ParseFile((u32 *)mesh_quick_shbin, sizeof(mesh_quick_shbin));
    if (s_quick_dvlb == nullptr)
    {
        return false;
    }
    shaderProgramInit(&s_quick_program);
    shaderProgramSetVsh(&s_quick_program, &s_quick_dvlb->DVLE[0]);
    {
        shaderInstance_s *vs = s_quick_program.vertexShader;
        s_spots_loc[0] = shaderInstanceGetUniformLocation(vs, "spot0");
        s_spots_loc[1] = shaderInstanceGetUniformLocation(vs, "spot1");
        s_spots_loc[2] = shaderInstanceGetUniformLocation(vs, "spot2");
        s_qpoint_loc = shaderInstanceGetUniformLocation(vs, "pointon");
        s_near_loc = shaderInstanceGetUniformLocation(vs, "nearon");
        if (shaderInstanceGetUniformLocation(vs, "mvp") != s_mvp_loc ||
            shaderInstanceGetUniformLocation(vs, "world") != s_world_loc ||
            shaderInstanceGetUniformLocation(vs, "amb") != s_lights_loc ||
            shaderInstanceGetUniformLocation(vs, "ptpar") != s_lights_loc + GFX_LIGHT_REGS - 3)
        {
            VitaLog("gfx: the short lighting's registers are not where expected");
        }
    }
    s_room_idx[0] = (uint16_t *)linearAlloc(kRoomIdx * 2);
    s_room_idx[1] = (uint16_t *)linearAlloc(kRoomIdx * 2);
    s_cut[0] = (CutVtx *)linearAlloc(kCut * sizeof(CutVtx));
    s_cut[1] = (CutVtx *)linearAlloc(kCut * sizeof(CutVtx));
    ShadowInit();
    for (int y = 0; y < 8; y++)
    {
        for (int x = 0; x < 128; x++)
        {
            ((u8 *)s_ramp.data)[(x >> 3) * 64 + Morton(x & 7, y)] = (u8)(x * 255 / 127);
        }
    }
    C3D_TexFlush(&s_ramp);
    C3D_TexSetFilter(&s_ramp, GPU_LINEAR, GPU_LINEAR);
    LightLock_Init(&s_static_lock);
    s_room_for_full = linearSpaceFree() > 24u * 1024 * 1024;
    VitaLog("gfx: ready, linear %u KB free, textures %s", (unsigned)(linearSpaceFree() / 1024),
            s_room_for_full ? "whole, with smaller copies" : "halved");
    s_ready = true;
    return true;
}

namespace
{
/* ---- run by the drawing core (or at once, when it is off) -------------- */
struct BeginCall { int buffer, dump, wide, sharp, save, fast; };
void ExecBegin(void *what)
{
    const BeginCall &c = *(const BeginCall *)what;
    /* Outside a frame, the other picture can be put on the screen's line. */
    if (!s_in_frame && c.wide != s_wide && s_targets[c.wide] != nullptr)
    {
        s_wide = c.wide;
        s_target = s_targets[c.wide];
        C3D_RenderTargetSetOutput(s_target, GFX_TOP, GFX_LEFT, kOutput);
    }
    if (s_in_frame || !C3D_FrameBegin(0))
    {
        return;
    }
    s_in_frame = true;
    s_sharp = c.sharp;
    s_fast = c.fast;
    s_room_idx_used = 0;
    s_cut_used = s_casts = 0;
    s_join.count = nullptr;
    s_buffer = c.buffer;
    s_used = s_first = 0;
    s_next = State();
    s_next.alpha = 0x44; /* ordinary transparency */
    s_batch = s_next;

    s_waited = false;
    s_casting = s_map_there = s_laying = s_shadow_mode = false;
    s_shadow_pieces = 0;
    s_camera = false;
    s_lit = false;
    s_lights_dirty = true;
    s_depth_write = true;
    s_depth_test = 0;
    s_fog_on = false;
    C3D_FrameDrawOn(s_target);
    Use2D();
    s_dumping = c.dump;
    s_saving = c.save;
    s_dump_lines = 0;
    if (s_dumping)
    {
        VitaLog("---- frame drawing, textures %d-bit", s_tex16 ? 16 : 32);
    }
}

uint32_t s_chip_wait; /* system ticks / 64 */
void WaitForChip()
{
    if (!s_in_frame || s_waited)
    {
        return;
    }
    s_waited = true;
    const u64 before = svcGetSystemTick();
    __atomic_store_n(&g_chip_since, before | 1, __ATOMIC_RELAXED);
    C3D_WaitLastFrame();
    __atomic_store_n(&g_chip_since, 0ull, __ATOMIC_RELAXED);
    const uint32_t waited = (uint32_t)((svcGetSystemTick() - before) >> 6);
    __atomic_add_fetch(&s_chip_wait, waited, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_chip_idle_all, waited, __ATOMIC_RELAXED);
    s_last_chip_ms = C3D_GetDrawingTime();
    NoteShared();
    s_chip_ms += s_last_chip_ms;
    s_chip_frames++;
    for (void *p : s_retired_before)
    {
        linearFree(p); /* every frame that could use it is drawn */
    }
    s_retired_before.clear();
    s_retired_before.swap(s_retired);
}
void ExecWait(void *) { WaitForChip(); }
void ExecSync(void *) { C3D_WaitLastFrame(); }

/* Is a ghost behind a wall?  The game asks for points of the scene; the answer
 * is read out of the finished picture's depth just before it is wiped, so it is
 * one picture late, as MioPan's is. */
struct ProbePoint { C3D_RenderTarget *target; int slot, column, row; float depth; };
ProbePoint    s_probes[32];
int           s_probe_count;
ProbePoint    s_new_points[32]; /* of the picture being put together */
int           s_new_probes;
volatile int8_t s_probe_answers[128]; /* 0 not known, 1 clear, 2 hidden */
void AnswerProbes()
{
    for (int i = 0; i < s_probe_count; i++)
    {
        const ProbePoint &p = s_probes[i];
        const uint32_t *depth = (const uint32_t *)p.target->frameBuf.depthBuf;
        const int x = 239 - p.row, y = p.column;
        const uint32_t there = depth[((y >> 3) * 30 + (x >> 3)) * 64 + Morton(x & 7, y & 7)] & 0xffffff;
        s_probe_answers[p.slot] = (float)there / 16777215.0f > p.depth ? 2 : 1;
    }
    s_probe_count = 0;
}

/* The picture before must be out of the target first.  This goes ahead of the
 * frame's commands, or of its first half when a copy of the screen cuts it. */
bool s_cleared;
void ClearTarget()
{
    if (!s_cleared)
    {
        s_cleared = true;
        WaitForChip();
        AnswerProbes();
        C3D_RenderTargetClear(s_target, C3D_CLEAR_ALL, 0x000000ff, 0);
    }
}

struct EndCall { uint32_t ring_used, shaped; };
void ExecEnd(void *what)
{
    if (!s_in_frame)
    {
        return;
    }
    Flush();
    ShapeWaitMark(((const EndCall *)what)->shaped); /* the fourth core's shapes are in memory */
    /* Jobs run here wrote colours into the ring: once, out of this core's cache. */
    const uint32_t ring_used = ((const EndCall *)what)->ring_used;
    if (ring_used > 0)
    {
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_ring[s_buffer], ring_used);
    }
    if (s_cut_used > 0)
    {
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_cut[s_buffer], s_cut_used * sizeof(CutVtx));
    }
    if (s_room_idx_used > 0)
    {
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_room_idx[s_buffer], s_room_idx_used * 2);
    }
    __atomic_add_fetch(&g_sent, s_sent, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_noted, s_noted, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_tris, s_tris, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_sent_all, s_sent, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_tris_all, s_tris, __ATOMIC_RELAXED);
    s_sent = s_noted = s_tris = 0;
    WaitForChip();
    ClearTarget();
    s_cleared = false;
    memcpy(s_probes, s_new_points, sizeof(s_probes));
    s_probe_count = s_new_probes;
    s_new_probes = 0;
    C3D_FrameEnd(0);
    if (C3D_GetCmdBufUsage() > s_cmd_peak)
    {
        s_cmd_peak = C3D_GetCmdBufUsage();
    }
    s_in_frame = false;
    if (s_saving)
    {
        SaveWrite();
        s_saving = 0;
    }
    if (s_dumping)
    {
        VitaLog("---- end of frame");
        s_dumping = 0;
    }
}

struct RegCall { unsigned long long reg; };
void ExecBlend(void *w) { s_next.alpha = ((const RegCall *)w)->reg; }
void ExecAlphaTest(void *w) { s_next.test = ((const RegCall *)w)->reg; }
void ExecScissor(void *w) { s_next.scissor = ((const RegCall *)w)->reg; }
void ExecDepth(void *w) { s_depth_test = ((const RegCall *)w)->reg; }
void ExecDepthWrite(void *w) { s_depth_write = ((const RegCall *)w)->reg != 0; }

void Call(DrawFn fn, unsigned long long reg)
{
    RegCall *c = (RegCall *)DrawCoreAlloc(fn, sizeof(RegCall));
    c->reg = reg;
    DrawCoreSend(0);
}

struct TrianglesCall
{
    GfxTex *tex;
    int     repeat_u, repeat_v, first, count, depth;
};
/* The vertices are already in place (or will be before the frame ends). */
void Triangles(GfxTex *t, bool repeat_u, bool repeat_v, int first, int count, int depth = 0)
{
    s_next.tex = t;
    s_next.depth = depth;
    s_next.repeat_u = t != nullptr && repeat_u;
    s_next.repeat_v = t != nullptr && repeat_v;
    if (!SameState(s_next, s_batch))
    {
        Flush();
        s_batch = s_next;
    }
    s_used = first + count;
}
void ExecTriangles(void *w)
{
    const TrianglesCall &c = *(const TrianglesCall *)w;
    if (s_in_frame)
    {
        Triangles(c.tex, c.repeat_u != 0, c.repeat_v != 0, c.first, c.count, c.depth);
    }
}
void ExecBrighten(void *w)
{
    const TrianglesCall &c = *(const TrianglesCall *)w;
    if (!s_in_frame)
    {
        return;
    }
    if (s_fast & (GFX_NO_BRIGHT | GFX_NO_DOTS)) /* measuring: its corners are passed over */
    {
        Flush();
        s_first = s_used = c.first + c.count;
        return;
    }
    const State keep = s_next;
    s_next = State();
    s_next.alpha = kBrightenBlend;
    if (c.repeat_u) /* the last pass is the soft one */
    {
        if (c.count > 6)
        {
            Triangles(nullptr, false, false, c.first, c.count - 6);
            Flush();
        }
        s_next.alpha = kLiftBlend;
        Triangles(nullptr, false, false, c.first + c.count - 6, 6);
    }
    else
    {
        Triangles(nullptr, false, false, c.first, c.count);
    }
    Flush();
    s_next = keep;
}
} // namespace

void GfxBeginFrame(void)
{
    if (!GfxInit() || g_rec)
    {
        return;
    }
    const int started = DrawCoreStart();
    if (started >= 0)
    {
        VitaLog("drawing core: %s", started ? "running on core 2" : "not available");
    }
    if (g_core_wanted != (DrawCoreOn() != 0))
    {
        DrawCoreSetOn(g_core_wanted);
        g_lights_known = false;
    }
    /* The frame before last must be with the chip before its memory is reused. */
    DrawCoreWait(g_end_mark);
    g_rec = true;
    g_buffer ^= 1;
    g_used = g_ring_used = 0;
    g_camera = g_3d = false;
    g_lights_known = false;
    BeginCall *c = (BeginCall *)DrawCoreAlloc(ExecBegin, sizeof(BeginCall));
    c->buffer = g_buffer;
    c->dump = s_dump_asked;
    c->save = s_save_asked;
    s_save_asked = 0;
    c->wide = s_wide_wanted;
    c->sharp = s_sharp_wanted;
    c->fast = g_fast = s_fast_wanted;
    s_dump_asked = 0;
    DrawCoreSend(0);
}

/* ---- copies of the screen --------------------------------------------- */

namespace
{
constexpr int kLive = 3, kStill = 2, kShotW = 256, kShotH = 1024;
C3D_Tex g_shot_tex[kLive + kStill];
GfxTex  g_shot[kLive + kStill];
int8_t  g_shot_state[kLive + kStill]; /* 0 not made, 1 there, -1 no room */

bool ShotReady(int i)
{
    if (g_shot_state[i] == 0)
    {
        C3D_Tex *t = &g_shot_tex[i];
        bool     ok = i < kLive ? C3D_TexInitVRAM(t, kShotW, kShotH, GPU_RGBA8) : false;
        if (!ok && linearSpaceFree() > 9u * 1024 * 1024)
        {
            ok = C3D_TexInit(t, kShotW, kShotH, i < kLive ? GPU_RGBA8 : GPU_RGB8);
        }
        g_shot_state[i] = ok ? 1 : -1;
        if (ok)
        {
            C3D_TexSetFilter(t, GPU_LINEAR, GPU_LINEAR);
            g_shot[i] = GfxTex{};
            g_shot[i].tex = t;
            g_shot[i].w = kShotW;
            g_shot[i].h = kShotH;
            g_shot[i].screen = 1;
        }
        VitaLog("copy of the screen %d: %s, linear %u KB free", i,
                !ok ? "no room" : i >= kLive ? "still" : "live", (unsigned)(linearSpaceFree() / 1024));
    }
    return g_shot_state[i] > 0;
}

struct ShotCall { C3D_Tex *to; };
void ExecShot(void *w)
{
    if (!s_in_frame)
    {
        return;
    }
    Flush();
    ClearTarget();
    const C3D_FrameBuf &fb = s_target->frameBuf;
    /* Rows of blocks: 240 dots across, then the texture's last 16 skipped. */
    const u32 row = 240 * 8 * 4, gap = (kShotW - 240) * 8 * 4;
    C3D_SyncTextureCopy((u32 *)fb.colorBuf, GX_BUFFER_DIM(row >> 4, 0),
                        (u32 *)((const ShotCall *)w)->to->data, GX_BUFFER_DIM(row >> 4, gap >> 4),
                        240u * fb.height * 4, BIT(3));
    /* What the chip remembers of its textures may be the copy before this one. */
    GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0x4, BIT(16));
}
} // namespace

int  GfxShotIndex(const GfxTex *t) { return t >= g_shot && t < g_shot + kLive + kStill ? (int)(t - g_shot) : -1; }
int  GfxColumns(void) { return s_wide_wanted && s_targets[1] != nullptr ? 800 : 400; }
bool GfxDrewSomething(void) { return g_rec && (g_used > 0 || g_ring_used > 0); }

GfxTex *GfxShotLive(unsigned in_use)
{
    for (int i = 0; g_rec && i < kLive; i++)
    {
        if (!(in_use >> i & 1) && ShotReady(i))
        {
            ShotCall *c = (ShotCall *)DrawCoreAlloc(ExecShot, sizeof(ShotCall));
            c->to = &g_shot_tex[i];
            DrawCoreSend(0);
            return &g_shot[i];
        }
    }
    return nullptr;
}

GfxTex *GfxShotLast(int keep, int *columns)
{
    const int i = kLive + (keep ? 1 : 0);
    if (!s_ready || !ShotReady(i))
    {
        return nullptr;
    }
    const u64 from = svcGetSystemTick();
    if (!g_rec)
    {
        GfxDrain(); /* the picture just sent is the newest */
    }
    const u8 *pic = PresentLast(columns);
    if (pic == nullptr)
    {
        return nullptr;
    }
    C3D_Tex  *t = &g_shot_tex[i];
    u8       *out = (u8 *)t->data;
    /* Half the columns do for an effect, in half the time. */
    const int step = !keep && *columns == 800 ? 2 : 1;
    *columns /= step;
    for (int by = 0; by < *columns; by += 8)
    {
        for (int bx = 0; bx < 240; bx += 8)
        {
            u8 *o = out + ((by / 8) * (kShotW / 8) + bx / 8) * 192;
            for (uint32_t y = 0; y < 8; y++)
            {
                const u8 *p = pic + ((by + y) * step * 240 + bx) * 3;
                for (uint32_t x = 0; x < 8; x++, p += 3)
                {
                    u8 *q = o + Morton(x, y) * 3;
                    q[0] = p[0];
                    q[1] = p[1];
                    q[2] = p[2];
                }
            }
        }
    }
    Clean(out, t->size);
    static int said;
    if (keep || said++ < 20) VitaLog("screen kept as a still, %lu us",
            (unsigned long)((svcGetSystemTick() - from) * 1000000 / SYSCLOCK_ARM11));
    return &g_shot[i];
}

void GfxSetDrawCore(int on) { g_core_wanted = on != 0; }
void GfxSetTex16(int on) { s_tex16 = on; }
uint32_t GfxFreeMemory(void) { return linearSpaceFree(); }
void GfxSetSharp(int level) { s_sharp_wanted = level; }
int  GfxCanSharp(void) { return s_room_for_full; }
void GfxSetWide(int on) { s_wide_wanted = on != 0; }
void GfxDumpFrame(void) { s_dump_asked = 1; }
void GfxSavePicture(void) { s_save_asked = 1; }
int  GfxSavedPicture(void) { return __atomic_exchange_n(&s_save_done, 0, __ATOMIC_RELAXED); }

void GfxWaitForChip(void)
{
    /* With the drawing core on, the wait happens there, not here. */
    if (g_rec && !DrawCoreOn())
    {
        DrawCoreAlloc(ExecWait, 0);
        DrawCoreSend(0);
    }
}

void GfxDrain(void)
{
    DrawCoreAlloc(ExecSync, 0);
    DrawCoreSend(1);
    DrawCoreDrain();
}

float GfxLastChipMs(void) { return s_last_chip_ms; }

void GfxTakeStats(float *chip_ms, float *command_peak, uint32_t *chip_wait)
{
    *chip_wait = __atomic_exchange_n(&s_chip_wait, 0, __ATOMIC_RELAXED);
    *chip_ms = s_chip_frames != 0 ? s_chip_ms / (float)s_chip_frames : 0.0f;
    *command_peak = s_cmd_peak;
    s_chip_ms = 0.0f;
    s_chip_frames = 0;
}

void GfxEndFrame(void)
{
    if (!g_rec)
    {
        return;
    }
    if (g_used > 0)
    {
        Clean(s_verts[g_buffer], g_used * sizeof(GfxVtx));
    }
    if (g_ring_used > 0)
    {
        Clean(s_ring[g_buffer], g_ring_used);
        if (ShapeCoreOn()) ShapeFlush(s_ring[g_buffer], g_ring_used);
    }
    EndCall *const end = (EndCall *)DrawCoreAlloc(ExecEnd, sizeof(EndCall));
    end->ring_used = g_ring_used;
    end->shaped = ShapeMark();
    DrawCoreSend(1);
    g_end_mark = DrawCoreMark();
    g_rec = false;
    g_frame++;
}

bool     GfxRecording(void) { return g_rec; }
uint32_t GfxFrame(void) { return g_frame; }

void GfxSetBlend(unsigned long long reg) { if (g_rec) Call(ExecBlend, reg); }
void GfxSetAlphaTest(unsigned long long reg) { if (g_rec) Call(ExecAlphaTest, reg); }
void GfxSetScissor(unsigned long long reg) { if (g_rec) Call(ExecScissor, reg); }

GfxVtx *GfxTriangles(GfxTex *t, bool repeat_u, bool repeat_v, int count, int depth)
{
    if (!g_rec || count <= 0)
    {
        return nullptr;
    }
    if (g_used + count > kMaxVerts)
    {
        if (s_dropped++ == 0)
        {
            VitaLog("gfx: too much to draw in one frame");
        }
        return nullptr;
    }
    TrianglesCall *c = (TrianglesCall *)DrawCoreAlloc(ExecTriangles, sizeof(TrianglesCall));
    *c = {t, repeat_u, repeat_v, (int)g_used, count, depth};
    DrawCoreSend(0);
    GfxVtx *out = s_verts[g_buffer] + g_used;
    g_used += count;
    if (t != nullptr)
    {
        t->last_frame = g_frame;
    }
    return out;
}

void GfxBrighten(float gain)
{
    /* Only over a 3D scene. */
    if (!g_rec || !g_3d)
    {
        return; /* no scene this frame: a menu, which stays as it is */
    }
    static const float at[6][2] = {{40, 0},   {360, 0}, {40, 240},
                                   {40, 240}, {360, 0}, {360, 240}};
    const int first = (int)g_used;
    /* From twice as bright on, the last doubling is a curve that leaves white
     * white, so skies and lamps keep their detail. */
    const bool soft = gain >= 1.99f;
    if (soft)
    {
        gain *= 0.5f;
    }
    while (gain > 1.001f && g_used + 6 <= kMaxVerts)
    {
        const float k = gain - 1.0f < 1.0f ? gain - 1.0f : 1.0f;
        GfxVtx *v = s_verts[g_buffer] + g_used;
        const uint8_t grey = (uint8_t)(k * 255.0f + 0.5f);
        for (int i = 0; i < 6; i++)
        {
            v[i] = {at[i][0], at[i][1], 0.5f, 0.0f, 0.0f, grey, grey, grey, 255};
        }
        g_used += 6;
        gain /= 1.0f + k;
    }
    if (soft && g_used + 6 <= kMaxVerts)
    {
        GfxVtx *v = s_verts[g_buffer] + g_used;
        for (int i = 0; i < 6; i++)
        {
            v[i] = {at[i][0], at[i][1], 0.5f, 0.0f, 0.0f, 255, 255, 255, 255};
        }
        g_used += 6;
    }
    if ((int)g_used > first)
    {
        TrianglesCall *c = (TrianglesCall *)DrawCoreAlloc(ExecBrighten, sizeof(TrianglesCall));
        *c = {nullptr, soft, 0, first, (int)g_used - first};
        DrawCoreSend(0);
    }
}

namespace
{
struct CameraCall { float view[16], projection[16]; };
void ExecCamera(void *w)
{
    const CameraCall &c = *(const CameraCall *)w;
    const float *view = c.view, *projection = c.projection;
    for (int row = 0; row < 4; row++)
    {
        for (int col = 0; col < 4; col++)
        {
            s_view_projection[row * 4 + col] =
                view[row * 4] * projection[col] + view[row * 4 + 1] * projection[4 + col] +
                view[row * 4 + 2] * projection[8 + col] + view[row * 4 + 3] * projection[12 + col];
        }
    }
    s_camera = true;
}

struct ProbeCall { int slot; float p[3]; };
void ExecProbe(void *w)
{
    const ProbeCall &c = *(const ProbeCall *)w;
    if (!s_in_frame || !s_camera || s_new_probes >= 32)
    {
        return;
    }
    float at[4];
    for (int i = 0; i < 4; i++)
    {
        at[i] = c.p[0] * s_view_projection[i] + c.p[1] * s_view_projection[4 + i] +
                c.p[2] * s_view_projection[8 + i] + s_view_projection[12 + i];
    }
    if (at[3] <= 0.0f)
    {
        return;
    }
    const int columns = s_target == s_targets[1] ? 800 : 400;
    const int column = (int)((0.5f + 0.4f * at[0] / at[3]) * columns), row = (int)(120.0f - 120.0f * at[1] / at[3]);
    if (column < 0 || column >= columns || row < 0 || row >= 240)
    {
        return;
    }
    s_new_points[s_new_probes++] = {s_target, c.slot, column, row, at[2] / at[3]};
}

struct FogCall { int on; float fog[4]; uint32_t rgb; };
void ExecFog(void *w)
{
    const FogCall &c = *(const FogCall *)w;
    s_fog_on = c.on != 0;
    for (int i = 0; c.on && i < 4; i++)
    {
        s_fog[i] = c.fog[i] / 255.0f;
    }
    s_fog_colour = c.rgb & 0xffffff;
}

struct LightsCall { int lit, data; GfxLights lights; };
void ExecLights(void *w)
{
    const LightsCall &c = *(const LightsCall *)w;
    GfxNowSetLights(!c.lit ? nullptr : c.data ? &c.lights : &s_lights);
}

struct MeshCall
{
    GfxTex         *tex;
    const GfxVtx   *v;
    const uint16_t *idx;
    const int8_t   *normals;
    int             count, has_world;
    float           world[16];
};
void ExecMesh(void *w)
{
    const MeshCall &c = *(const MeshCall *)w;
    if (!s_in_frame || !s_camera || (s_lit && c.normals == nullptr))
    {
        return;
    }
    if (s_fast & GFX_NO_PEOPLE) return;
    s_noted++;
    s_tris += c.count / 3;
    const int8_t *const normals = s_lit ? c.normals : nullptr;
    if (Same3D(c.tex, c.has_world ? c.world : nullptr) && Joins(false, c.v, normals, c.idx, c.count))
    {
        return;
    }
    Begin3D(c.tex, c.has_world ? c.world : nullptr);
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, c.v, sizeof(GfxVtx), 3, 0x210);
    if (s_lit)
    {
        BufInfo_Add(buf, c.normals, 4, 1, 0x3);
    }
    DrawIndexed(false, c.v, normals, c.idx, c.count);
    if (s_saving)
    {
        SaveDraw(1, c.tex, s_next, c.has_world ? c.world : nullptr, c.v, sizeof(GfxVtx), -1, c.idx,
                 c.count, s_lit ? c.normals : nullptr, nullptr);
    }
}
} // namespace

static struct { bool set; float view[16], projection[16]; } g_camera_kept;

static struct { bool set, on; float fog[4]; uint32_t rgb; } g_fog_kept;

void GfxSetCamera(const float *view, const float *projection)
{
    g_camera_kept.set = true;
    memmove(g_camera_kept.view, view, sizeof(g_camera_kept.view));
    memmove(g_camera_kept.projection, projection, sizeof(g_camera_kept.projection));
    if (!g_rec)
    {
        return;
    }
    CameraCall *c = (CameraCall *)DrawCoreAlloc(ExecCamera, sizeof(CameraCall));
    memcpy(c->view, view, sizeof(c->view));
    memcpy(c->projection, projection, sizeof(c->projection));
    DrawCoreSend(0);
    g_camera = true;
}

/* 1 hidden, 0 clear, -1 not known yet. */
int GfxPointHidden(int slot, const float *point)
{
    if (slot < 0 || slot >= 128)
    {
        return -1;
    }
    if (g_rec && g_camera)
    {
        ProbeCall *c = (ProbeCall *)DrawCoreAlloc(ExecProbe, sizeof(ProbeCall));
        c->slot = slot;
        memcpy(c->p, point, sizeof(c->p));
        DrawCoreSend(0);
    }
    return s_probe_answers[slot] - 1;
}

/* The camera stays where it was, as on the PS2: the step that takes a photo sets
 * none, and lost the whole scene. */
void GfxResumeCamera(void)
{
    if (g_rec && !g_camera && g_camera_kept.set)
    {
        const auto k = g_camera_kept;
        GfxSetCamera(k.view, k.projection);
    }
}


/* The program ends: nothing the chip still reads may be given back. */
void GfxFinish(void)
{
    if (s_ready) C3D_WaitLastFrame();
}

void GfxSetFog(bool on, const float *fog, uint32_t rgb)
{
    g_fog_kept.set = true;
    g_fog_kept.on = on;
    g_fog_kept.rgb = rgb;
    for (int i = 0; i < 4; i++)
    {
        g_fog_kept.fog[i] = fog[i];
    }
    if (!g_rec)
    {
        return;
    }
    FogCall *c = (FogCall *)DrawCoreAlloc(ExecFog, sizeof(FogCall));
    c->on = on;
    c->rgb = rgb;
    if (on)
    {
        memcpy(c->fog, fog, sizeof(c->fog));
    }
    DrawCoreSend(0);
}

/* The mist stays as it was from picture to picture, and also when it was changed
 * in a step that is not drawn. */
void GfxResumeFog(void)
{
    if (g_rec && g_fog_kept.set)
    {
        const auto k = g_fog_kept;
        GfxSetFog(k.on, k.fog, k.rgb);
    }
}

void GfxSetDepth(unsigned long long test) { if (g_rec) Call(ExecDepth, test); }

void GfxNowSetLights(const GfxLights *lights)
{
    s_lit = lights != nullptr;
    if (s_lit && lights != &s_lights && memcmp(&s_lights, lights, sizeof(s_lights)) != 0)
    {
        s_lights = *lights;
        s_lights_dirty = true;
    }
}

/* memcmp() goes byte by byte, and this runs for every character mesh. */
static bool SameWords(const void *a, const void *b, uint32_t bytes)
{
    const uint32_t *x = (const uint32_t *)a, *y = (const uint32_t *)b;
    for (uint32_t i = 0; i < bytes / 4; i++)
    {
        if (x[i] != y[i])
        {
            return false;
        }
    }
    return true;
}

static unsigned g_lights_stamp;
void GfxSetLights(const GfxLights *lights) { GfxSetLightsStamped(lights, 0); }
void GfxSetLightsStamped(const GfxLights *lights, unsigned stamp)
{
    if (!g_rec)
    {
        return;
    }
    const bool known = g_lights_known && stamp != 0 && stamp == g_lights_stamp;
    const bool data = lights != nullptr && !known &&
                      (!g_lights_known || !SameWords(&g_lights, lights, sizeof(g_lights)));
    if (lights != nullptr)
    {
        g_lights_stamp = stamp;
    }
    const uint32_t head = (uint32_t)offsetof(LightsCall, lights);
    LightsCall *c = (LightsCall *)DrawCoreAlloc(ExecLights,
                                                data ? (uint32_t)sizeof(LightsCall) : head);
    c->lit = lights != nullptr;
    c->data = data;
    if (data)
    {
        c->lights = *lights;
        g_lights = *lights;
        g_lights_known = true;
    }
    DrawCoreSend(0);
}

void GfxSetDepthWrite(bool write) { if (g_rec) Call(ExecDepthWrite, write); }

void GfxSetFast(int parts) { s_fast_wanted = parts; }
int  GfxWideNow(void) { return s_wide; }
int  GfxFast(void) { return s_fast_wanted; }

/* Places for a moving shape, behind the one before, so that the two can be one
 * draw.  v and normals are where the chip is to start counting: the shape's own
 * vertices begin at `base`, and its indices count from there. */
bool GfxMeshAlloc(int vertices, int indices, bool lit, GfxVtx **v, uint16_t **idx, int8_t **normals, int *base)
{
    constexpr int kVerts = 4096, kIdx = 10240;
    static struct { GfxVtx *v; int8_t *n; uint16_t *idx; int used, idx_used; uint32_t frame; } part;
    *base = 0;
    if ((g_fast & GFX_JOIN) != 0 && vertices <= kVerts / 4 && indices <= kIdx / 4)
    {
        if (part.frame != g_frame)
        {
            part = {nullptr, nullptr, nullptr, 0, 0, g_frame};
        }
        if (part.v == nullptr || part.used + vertices > kVerts)
        {
            part.v = (GfxVtx *)GfxFrameAlloc(kVerts * sizeof(GfxVtx));
            part.n = (int8_t *)GfxFrameAlloc(kVerts * 4);
            part.used = 0;
        }
        if (part.idx == nullptr || part.idx_used + indices > kIdx)
        {
            part.idx = (uint16_t *)GfxFrameAlloc(kIdx * 2);
            part.idx_used = 0;
        }
        if (part.v != nullptr && part.n != nullptr && part.idx != nullptr)
        {
            *v = part.v;
            *normals = lit ? part.n : nullptr;
            *idx = part.idx + part.idx_used;
            *base = part.used;
            part.used += vertices;
            part.idx_used += indices;
            return true;
        }
        part.v = nullptr;
        part.idx = nullptr;
    }
    *v = (GfxVtx *)GfxFrameAlloc((uint32_t)vertices * sizeof(GfxVtx));
    *idx = (uint16_t *)GfxFrameAlloc((uint32_t)indices * 2);
    *normals = lit ? (int8_t *)GfxFrameAlloc((uint32_t)vertices * 4) : nullptr;
    return *v != nullptr && *idx != nullptr && (!lit || *normals != nullptr);
}

/* A room's colours, likewise: where the span follows the one before in the same
 * room, or nearly, its colours do so too, and both count from `origin`. */
uint8_t *GfxRoomColours(unsigned mesh, int first_vertex, int vertices, int *origin)
{
    constexpr int kPart = 4096; /* vertices */
    static struct { uint8_t *at, *end, *start; unsigned mesh; int origin, last; uint32_t frame; } run;
    *origin = -1;
    if ((g_fast & (GFX_JOIN | GFX_CULL)) == 0 || vertices > kPart / 4)
    {
        return (uint8_t *)GfxFrameAlloc((uint32_t)vertices * 4);
    }
    if (run.frame != g_frame)
    {
        run = {nullptr, nullptr, nullptr, 0, 0, 0, g_frame};
    }
    if (run.start != nullptr && run.mesh == mesh && first_vertex >= run.last && first_vertex - run.last <= 128 &&
        run.start + (first_vertex - run.origin + vertices) * 4 <= run.end)
    {
        run.last = first_vertex + vertices;
        run.at = run.start + (run.last - run.origin) * 4;
        *origin = run.origin;
        return run.start + (first_vertex - run.origin) * 4;
    }
    if (run.at == nullptr || run.at + vertices * 4 > run.end)
    {
        run.at = (uint8_t *)GfxFrameAlloc(kPart * 4);
        run.end = run.at + kPart * 4;
        if (run.at == nullptr)
        {
            run.start = nullptr;
            return (uint8_t *)GfxFrameAlloc((uint32_t)vertices * 4);
        }
    }
    run.start = run.at;
    run.mesh = mesh;
    run.origin = *origin = first_vertex;
    run.last = first_vertex + vertices;
    run.at += vertices * 4;
    return run.start;
}

void *GfxFrameAlloc(uint32_t bytes)
{
    const uint32_t at = (g_ring_used + 15u) & ~15u;
    if (!g_rec || at + bytes > kRingBytes)
    {
        static bool said;
        if (g_rec && !said)
        {
            said = true;
            VitaLog("gfx: too much 3D in one frame");
        }
        return nullptr;
    }
    g_ring_used = at + bytes;
    return s_ring[g_buffer] + at;
}

void GfxMark3D(GfxTex *t)
{
    g_3d = g_3d || g_camera;
    if (t != nullptr)
    {
        t->last_frame = g_frame;
    }
}

void GfxDrawMesh(GfxTex *t, const float *world, const GfxVtx *v, const uint16_t *idx, int count,
                 const int8_t *normals)
{
    if (!g_rec || v == nullptr || idx == nullptr || count <= 0)
    {
        return;
    }
    GfxMark3D(t);
    MeshCall *c = (MeshCall *)DrawCoreAlloc(ExecMesh, sizeof(MeshCall));
    c->tex = t;
    c->v = v;
    c->idx = idx;
    c->normals = normals;
    c->count = count;
    c->has_world = world != nullptr;
    if (world != nullptr)
    {
        memcpy(c->world, world, sizeof(c->world));
    }
    DrawCoreSend(0);
}

void *GfxJob(void (*fn)(void *), uint32_t bytes)
{
    if (!g_rec)
    {
        return nullptr;
    }
    g_lights_known = false; /* a job may set its own */
    return DrawCoreAlloc(fn, bytes);
}

void GfxJobSend(void) { DrawCoreSend(0); }

unsigned GfxStaticCreate(const GfxStaticVtx *v, int vertices, const uint16_t *idx, int indices,
                         const int8_t *normals)
{
    if (v == nullptr || idx == nullptr || vertices <= 0 || indices <= 0)
    {
        return 0;
    }
    Static s;
    s.vertex_count = vertices;
    s.index_count = indices;
    s.vertices = (GfxStaticVtx *)linearAlloc(vertices * sizeof(GfxStaticVtx));
    s.indices = (uint16_t *)linearAlloc(indices * 2);
    s.normals = (int8_t *)linearAlloc(vertices * 4);
    if (s.vertices == nullptr || s.indices == nullptr || s.normals == nullptr)
    {
        linearFree(s.vertices);
        linearFree(s.indices);
        linearFree(s.normals);
        return 0;
    }
    memcpy(s.vertices, v, vertices * sizeof(GfxStaticVtx));
    memcpy(s.indices, idx, indices * 2);
    Clean(s.vertices, vertices * sizeof(GfxStaticVtx));
    Clean(s.indices, indices * 2);
    memcpy(s.normals, normals, vertices * 4);
    Clean(s.normals, vertices * 4);
    LightLock_Lock(&s_static_lock);
    s_static.emplace(++s_next_static, s);
    LightLock_Unlock(&s_static_lock);
    return s_next_static;
}

namespace
{
struct IdCall { unsigned id; };
/* After the draws already queued, which is why it goes the same way. */
void ExecStaticRelease(void *w)
{
    LightLock_Lock(&s_static_lock);
    const auto found = s_static.find(((const IdCall *)w)->id);
    if (found != s_static.end())
    {
        s_retired.push_back(found->second.vertices);
        s_retired.push_back(found->second.indices);
        s_retired.push_back(found->second.normals);
        s_static.erase(found);
    }
    LightLock_Unlock(&s_static_lock);
}

struct StaticCall
{
    GfxTex        *tex;
    const uint8_t *colours;
    unsigned       id;
    int            first_vertex, vertex_count, first_index, index_count, has_world;
    float          world[16];
};
void ExecStaticDraw(void *w)
{
    const StaticCall &c = *(const StaticCall *)w;
    GfxNowStaticDraw(c.tex, c.has_world ? c.world : nullptr, c.id, c.first_vertex, c.vertex_count,
                     c.first_index, c.index_count, c.colours, -1);
}
} // namespace

namespace
{
void ShadowState(GPU_WRITEMASK write, GPU_TESTFUNC depth, bool blend)
{
    C3D_StencilTest(false, GPU_ALWAYS, 0, 0xff, 0); /* the map has no marks to ask */
    C3D_DepthTest(depth != GPU_ALWAYS, depth, write);
    C3D_AlphaTest(blend, GPU_GREATER, 0);
    if (blend) /* the screen's own opacity stays as it is */
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE);
    else
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    if (s_fast & GFX_NO_DOTS) C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, 0, 8, 8);
    else C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    s_shadow_mode = true;
}
void MapAttributes()
{
    C3D_BindProgram(&s_mesh_program);
    C3D_AttrInfo *attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 2);
    AttrInfo_AddLoader(attr, 2, GPU_UNSIGNED_BYTE, 4);
}
void MapVertices(const void *v)
{
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, v, sizeof(GfxVtx), 3, 0x210);
}
/* The chip stops for good on a number that is not one, or too big for its 24 bits. */
bool Fits(const float *v, int n)
{
    for (int i = 0; i < n; i++)
    {
        uint32_t bits;
        memcpy(&bits, v + i, 4);
        if ((bits >> 23 & 0xff) > 127 + 60)
        {
            static int said;
            if (said++ < 5) VitaLog("shadow: a number the chip cannot take");
            return false;
        }
    }
    return true;
}
void ExecCastBegin(void *)
{
    s_casting = s_map_there = s_laying = false;
    s_casters = 0;
    if (!s_in_frame || !s_camera || s_map == nullptr)
    {
        return;
    }
    Flush();
    s_casting = true;
    C3D_TexBind(0, nullptr); /* the map may still be there, from the one before */
    C3D_FrameDrawOn(s_map);
    ShadowState(GPU_WRITE_COLOR, GPU_ALWAYS, false);
    C3D_CullFace(GPU_CULL_NONE);
    MapAttributes();
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, GPU_CONSTANT, GPU_CONSTANT);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    C3D_TexEnvColor(env, 0);
    C3D_TexEnvInit(C3D_GetTexEnv(1));
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_fog_loc, 1.0f, 1.0f, 1.0f, 0.0f);
    for (int i = 0; i < 4; i++)
    {
        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_mvp_loc + i, i == 0, i == 1, 0.0f, i == 2 ? -0.5f : i == 3);
    }
    MapVertices(s_map_wipe);
    C3D_DrawArrays(GPU_TRIANGLES, 0, 3);
    C3D_TexEnvColor(C3D_GetTexEnv(0), 0xffffffff);
}
struct CastCall { const GfxVtx *v; const uint16_t *idx; int count, has_world; float world[16]; };
void ExecCast(void *w)
{
    const CastCall &c = *(const CastCall *)w;
    if (!s_casting)
    {
        return;
    }
    if (s_fast & GFX_NO_CAST)
    {
        s_casters++;
        return;
    }
    /* The light's camera stays for all of a caster's parts. */
    static bool  had;
    static float was[16];
    if (s_casters > 0 && had == (c.has_world != 0) && (!had || memcmp(was, c.world, sizeof(was)) == 0) &&
        Joins(true, c.v, nullptr, c.idx, c.count))
    {
        s_casters++;
        return;
    }
    float m[16];
    ToClip(m, c.has_world ? c.world : nullptr, s_view_projection);
    if (!Fits(m, 16))
    {
        return;
    }
    had = c.has_world != 0;
    if (had)
    {
        memcpy(was, c.world, sizeof(was));
    }
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_mvp_loc + 0, m[0], m[4], m[8], m[12]);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_mvp_loc + 1, m[1], m[5], m[9], m[13]);
    /* Depth is not asked for: half way, so that nothing is cut off by it. */
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_mvp_loc + 2, -0.5f * m[3], -0.5f * m[7], -0.5f * m[11], -0.5f * m[15]);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_mvp_loc + 3, m[3], m[7], m[11], m[15]);
    MapVertices(c.v);
    DrawIndexed(true, c.v, nullptr, c.idx, c.count);
    s_casters++;
}
void ExecCastEnd(void *)
{
    if (!s_casting)
    {
        return;
    }
    s_casting = false;
    memcpy(s_map_vp, s_view_projection, sizeof(s_map_vp)); /* still the light's */
    /* What was drawn goes out to the map, and what the chip remembers of the
     * map's last picture is dropped (CitroGX, chapter 9). */
    GPUCMD_AddWrite(GPUREG_FRAMEBUFFER_FLUSH, 1);
    GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0x4, BIT(16));
    C3D_FrameDrawOn(s_target);
    s_map_there = s_casters > 0;
}
struct ShadowLightCall { float dark, plane[4], light[3]; };
void ExecShadowLight(void *w)
{
    const ShadowLightCall &c = *(const ShadowLightCall *)w;
    memcpy(s_sh_plane, c.plane, sizeof(s_sh_plane));
    memcpy(s_sh_light, c.light, sizeof(s_sh_light));
    s_sh_dark = c.dark;
}
/* Only the part of a triangle the shadow can fall on.  The chip's time goes by the dots it is
 * given, even ones it then drops (test 58: whole floors took 17 ms at 800, without one dot
 * painted still 12), and a floor's triangles are far larger than a shadow. */
struct Corner { float p[3], n[3], at[3]; }; /* place, normal; the map's row and column, and the lamp's side */
int CutBy(Corner *to, const Corner *from, int n, int which, float sign, float limit)
{
    int k = 0;
    for (int i = 0; i < n; i++)
    {
        const Corner &a = from[i], &b = from[i + 1 == n ? 0 : i + 1];
        const float   da = limit - sign * a.at[which], db = limit - sign * b.at[which];
        if (da >= 0.0f) to[k++] = a;
        if ((da >= 0.0f) != (db >= 0.0f))
        {
            float t = da / (da - db);
            if (!(t >= 0.0f && t <= 1.0f)) t = 0.0f; /* not a number: the chip must never get one */
            Corner &c = to[k++];
            for (int j = 0; j < 3; j++)
            {
                c.p[j] = a.p[j] + (b.p[j] - a.p[j]) * t;
                c.n[j] = a.n[j] + (b.n[j] - a.n[j]) * t;
                c.at[j] = a.at[j] + (b.at[j] - a.at[j]) * t;
            }
        }
    }
    return k;
}
/* How many corners went to out (room for left), or -1: no room. */
int CutTriangles(CutVtx *out, int left, const GfxStaticVtx *v, const int8_t *nrm, const uint16_t *idx, int count,
                 const float *mx, const float *my, const float *edge, const float *sun)
{
    constexpr float kWide = 1.02f; /* the map's last texel fades out past its edge */
    int made = 0;
    for (int i = 0; i + 2 < count; i += 3)
    {
        Corner a[18], b[18]; /* eight at most, if the numbers were exact */
        bool   turned = true;
        for (int k = 0; k < 3; k++)
        {
            const GfxStaticVtx &q = v[idx[i + k]];
            const int8_t *const m = nrm + idx[i + k] * 4;
            Corner &c = a[k];
            c.p[0] = q.x; c.p[1] = q.y; c.p[2] = q.z;
            c.at[0] = mx[0] * q.x + mx[1] * q.y + mx[2] * q.z + mx[3];
            c.at[1] = my[0] * q.x + my[1] * q.y + my[2] * q.z + my[3];
            c.at[2] = edge[0] * q.x + edge[1] * q.y + edge[2] * q.z + edge[3];
            for (int j = 0; j < 3; j++) c.n[j] = m[j];
            /* as the shader has it: turned from the light, and it has a normal at all */
            if (sun[0] * c.n[0] + sun[1] * c.n[1] + sun[2] * c.n[2] > 0.0f ||
                c.n[0] * c.n[0] + c.n[1] * c.n[1] + c.n[2] * c.n[2] < 15800.0f) turned = false;
        }
        if (turned) continue;
        int  over[5] = {};
        for (int k = 0; k < 3; k++)
        {
            over[0] += a[k].at[0] > kWide; over[1] += a[k].at[0] < -kWide;
            over[2] += a[k].at[1] > kWide; over[3] += a[k].at[1] < -kWide;
            over[4] += a[k].at[2] < 0.0f;
        }
        if (over[0] == 3 || over[1] == 3 || over[2] == 3 || over[3] == 3 || over[4] == 3) continue;
        int     n = 3;
        Corner *from = a, *to = b;
        for (int e = 0; e < 5 && n >= 3; e++)
        {
            if (over[e] == 0) continue;
            n = CutBy(to, from, n, e >> 1, e == 4 || (e & 1) ? -1.0f : 1.0f, e == 4 ? 0.0f : kWide);
            std::swap(from, to);
        }
        if (n < 3) continue;
        if (made + (n - 2) * 3 > left) return -1;
        for (int k = 1; k + 1 < n; k++)
            for (const int j : {0, k, k + 1})
            {
                const Corner &c = from[j];
                out[made++] = {c.p[0], c.p[1], c.p[2], {(int8_t)lrintf(c.n[0]), (int8_t)lrintf(c.n[1]), (int8_t)lrintf(c.n[2]), 0}};
            }
    }
    return made;
}
struct ShadowCall { unsigned id; int first_vertex, vertex_count, first_index, index_count, has_world; float world[16]; };
/* Can the shadow fall into this box?  x and y: the map's rows, seen from -1 to 1; edge: below 0 on the lamp's side. */
bool Falls(const Static::Group &g, const float *x, const float *y, const float *edge)
{
    const auto at = [&](const float *r) { return r[0] * g.mid[0] + r[1] * g.mid[1] + r[2] * g.mid[2] + r[3]; };
    const auto wide = [&](const float *r) { return fabsf(r[0]) * g.half[0] + fabsf(r[1]) * g.half[1] + fabsf(r[2]) * g.half[2]; };
    constexpr float kNear = 1.02f;
    return fabsf(at(x)) <= wide(x) + kNear && fabsf(at(y)) <= wide(y) + kNear && at(edge) + wide(edge) >= 0.0f;
}
void ExecShadow(void *w)
{
    const ShadowCall &c = *(const ShadowCall *)w;
    if (!s_in_frame || !s_camera || !s_map_there || s_sh_dark <= 0.0f)
    {
        return;
    }
    LightLock_Lock(&s_static_lock);
    const auto found = s_static.find(c.id);
    Static *const s = found == s_static.end() ? nullptr : &found->second;
    LightLock_Unlock(&s_static_lock);
    /* Only what was drawn just now: its indices then count from first_vertex. */
    if (s == nullptr || c.index_count <= 0 || c.first_index < 0 ||
        c.first_vertex + c.vertex_count > s->vertex_count ||
        c.first_index + c.index_count > s->index_count)
    {
        return;
    }
    const auto off = s->rebased.find(c.first_index);
    const int  base = off == s->rebased.end() ? 0 : off->second; /* what its indices count from */
    if (base != 0 && base != c.first_vertex)
    {
        return;
    }
    const bool whole = (s_fast & GFX_LAY_WHOLE) != 0 || g_shadow_whole || s_cut[s_buffer] == nullptr;
    if (!s_laying)
    {
        s_laying = true;
        Flush();
        /* The cut pieces' depth is not the same to the last bit, so they are brought a
         * little nearer (below), and the marks keep a dot from being darkened twice where
         * two surfaces lie that close. */
        ShadowState(GPU_WRITE_COLOR, whole ? GPU_EQUAL : GPU_GEQUAL, true);
        if (!whole)
        {
            C3D_StencilTest(true, GPU_NOTEQUAL, ++s_casts & 0xff, 0xff, 0xff);
            C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, GPU_STENCIL_REPLACE);
        }
        if (s_fast & GFX_NO_LAY_DOTS) C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, 0, 8, 8);
        C3D_CullFace(PORT_CULL);
        C3D_BindProgram(&s_shadow_program);
        C3D_AttrInfo *attr = C3D_GetAttrInfo();
        AttrInfo_Init(attr);
        AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
        AttrInfo_AddLoader(attr, 1, GPU_BYTE, 4);
        C3D_TexBind(0, s_fast & GFX_LAY_NO_MAP ? nullptr : &s_map_tex);
        C3D_TexBind(1, &s_ramp); /* only unit 0 may be given none: citro3d looks into the others */
        C3D_TexEnv *env = C3D_GetTexEnv(0); /* black, as thick as the map is covered */
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env, C3D_RGB, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_RGB, GPU_REPLACE);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
        env = C3D_GetTexEnv(1); /* and not on the lamp's side of her */
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_PREVIOUS, GPU_TEXTURE1, GPU_PRIMARY_COLOR);
        C3D_TexEnvOpAlpha(env, GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_R, GPU_TEVOP_A_SRC_ALPHA);
        C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, s_sh_fog, s_fog_on ? s_fog[0] : 1.0f, s_fog_on ? s_fog[1] : 1.0f,
                      s_fog_on ? s_fog[2] : 1.0f, s_fog_on ? s_fog[3] : 0.0f);
    }
    const float *world = c.has_world ? c.world : nullptr;
    float m[16], seen[16];
    ToClip(seen, world, s_view_projection);
    ToClip(m, world, s_map_vp); /* flat: w is 1 all over */
    if (!Fits(seen, 16) || !Fits(m, 16) || !Fits(s_sh_plane, 4) || !Fits(s_sh_light, 3))
    {
        return;
    }
    s_shadow_pieces++;
    if (s_fast & GFX_NO_LAY) return;
    static const float kSame[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float *a = world != nullptr ? world : kSame;
    float row[4], sun[3];
    for (int i = 0; i < 4; i++)
    {
        row[i] = a[i * 4] * s_sh_plane[0] + a[i * 4 + 1] * s_sh_plane[1] + a[i * 4 + 2] * s_sh_plane[2] +
                 a[i * 4 + 3] * s_sh_plane[3];
    }
    float size = 0.0f;
    for (int i = 0; i < 3; i++)
    {
        sun[i] = a[i * 4] * s_sh_light[0] + a[i * 4 + 1] * s_sh_light[1] + a[i * 4 + 2] * s_sh_light[2];
        size += sun[i] * sun[i];
    }
    size = size > 1e-12f ? 1.0f / (127.0f * sqrtf(size)) : 0.0f;
    const float mx[4] = {m[0], m[4], m[8], m[12]}, my[4] = {m[1], m[5], m[9], m[13]};
    const std::vector<Static::Group> &groups = Groups(*s, base, c.first_index, c.index_count);
    const int count = (int)groups.size();
    s_shadow_all += c.index_count / 3;
    int cut = 0;
    if (!whole)
    {
        CutVtx *const to = s_cut[s_buffer] + s_cut_used;
        const int     left = kCut - s_cut_used;
        for (int i = 0; i < count && cut >= 0; i++)
        {
            if (!Falls(groups[i], mx, my, row)) continue;
            const int n = CutTriangles(to + cut, left - cut, s->vertices + base, s->normals + base * 4,
                                       s->indices + c.first_index + i * kGroup, std::min(kGroup, c.index_count - i * kGroup), mx, my, row, sun);
            if (n < 0)
            {
                static int said;
                if (said++ < 3) VitaLog("shadow: no room for its pieces");
                break; /* what fits is laid */
            }
            cut += n;
        }
        if (cut == 0) return;
        /* Nearer by three parts in a thousand, and by two of the depth's steps. */
        for (int i = 0; i < 4; i++) seen[i * 4 + 2] = seen[i * 4 + 2] * 1.003f + seen[i * 4 + 3] * (2.0f / 16777216.0f);
    }
    SendMvp(s_sh_mvp, seen);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_sh_map + 0, 0.5f * m[0], 0.5f * m[4], 0.5f * m[8], 0.5f * m[12] + 0.5f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_sh_map + 1, 0.5f * m[1], 0.5f * m[5], 0.5f * m[9], 0.5f * m[13] + 0.5f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_sh_edge, row[0] / 40.0f, row[1] / 40.0f, row[2] / 40.0f, row[3] / 40.0f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, s_sh_sun, sun[0] * size, sun[1] * size, sun[2] * size, s_sh_dark);
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    if (!whole)
    {
        BufInfo_Add(buf, s_cut[s_buffer] + s_cut_used, sizeof(CutVtx), 2, 0x10);
        C3D_DrawArrays(GPU_TRIANGLES, 0, cut);
        s_cut_used += cut;
        s_shadow_drawn += cut / 3;
        return;
    }
    BufInfo_Add(buf, s->vertices + base, sizeof(GfxStaticVtx), 1, 0x0);
    BufInfo_Add(buf, s->normals + base * 4, 4, 1, 0x1);
    for (int i = 0; i < count;)
    {
        if (!g_shadow_whole && !Falls(groups[i], mx, my, row)) { i++; continue; }
        int end = i + 1, last = end; /* one that is missed costs less than a new draw */
        while (end < count && end - last < 2)
        {
            if (g_shadow_whole || Falls(groups[end], mx, my, row)) last = end + 1;
            end++;
        }
        const int from = i * kGroup, n = std::min(last * kGroup, c.index_count) - from;
        C3D_DrawElements(GPU_TRIANGLES, n, C3D_UNSIGNED_SHORT, s->indices + c.first_index + from);
        s_shadow_drawn += n / 3;
        i = last;
    }
}
void ExecShadowsDone(void *)
{
    if (s_in_frame && s_shadow_mode)
    {
        LeaveShadows();
    }
    __atomic_add_fetch(&g_shadow_pieces, s_shadow_pieces, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_shadow_drawn, s_shadow_drawn, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_shadow_all, s_shadow_all, __ATOMIC_RELAXED);
    s_shadow_pieces = s_shadow_drawn = s_shadow_all = 0;
    s_map_there = s_laying = false;
}
} // namespace

/* The game thread's side.  The light's camera is set with GfxSetCamera. */
void GfxShadowBegin(void) { if (g_rec) { DrawCoreAlloc(ExecCastBegin, 0); DrawCoreSend(0); } }
void GfxShadowEnd(void)   { if (g_rec) { DrawCoreAlloc(ExecCastEnd, 0); DrawCoreSend(0); } }
void GfxShadowsDone(void) { if (g_rec) { DrawCoreAlloc(ExecShadowsDone, 0); DrawCoreSend(0); } }
void GfxShadowCast(const float *world, const GfxVtx *v, const uint16_t *idx, int count)
{
    if (!g_rec || v == nullptr || idx == nullptr || count <= 0)
    {
        return;
    }
    CastCall *c = (CastCall *)DrawCoreAlloc(ExecCast, sizeof(CastCall));
    c->v = v;
    c->idx = idx;
    c->count = count;
    c->has_world = world != nullptr;
    if (world != nullptr)
    {
        memcpy(c->world, world, sizeof(c->world));
    }
    DrawCoreSend(0);
}
void GfxShadowLight(float dark, const float *plane, const float *to_light)
{
    if (!g_rec)
    {
        return;
    }
    ShadowLightCall *c = (ShadowLightCall *)DrawCoreAlloc(ExecShadowLight, sizeof(ShadowLightCall));
    c->dark = dark;
    memcpy(c->plane, plane, sizeof(c->plane));
    memcpy(c->light, to_light, sizeof(c->light));
    DrawCoreSend(0);
}
void GfxShadowDraw(const float *world, unsigned id, int first_vertex, int vertex_count, int first_index,
                   int index_count)
{
    if (!g_rec)
    {
        return;
    }
    ShadowCall *c = (ShadowCall *)DrawCoreAlloc(ExecShadow, sizeof(ShadowCall));
    *c = {id, first_vertex, vertex_count, first_index, index_count, world != nullptr, {}};
    if (world != nullptr)
    {
        memcpy(c->world, world, sizeof(c->world));
    }
    DrawCoreSend(0);
}

void GfxStaticRelease(unsigned id)
{
    IdCall *c = (IdCall *)DrawCoreAlloc(ExecStaticRelease, sizeof(IdCall));
    c->id = id;
    DrawCoreSend(0);
}

/* The indices of a room's span, counted from `origin`, without the groups that
 * are off the picture.  How many, or -1: no place left. */
static int RoomIndices(Static &s, const float *world, int origin, int first_index, int index_count, uint16_t *out)
{
    const auto off = s.rebased.find(first_index);
    const int  base = off == s.rebased.end() ? 0 : off->second;
    const uint16_t *in = s.indices + first_index;
    if ((s_fast & GFX_CULL) == 0)
    {
        for (int i = 0; i < index_count; i++)
        {
            out[i] = (uint16_t)(in[i] + base - origin);
        }
        return index_count;
    }
    float m[16], side[5][4], wide[5][3];
    ToClip(m, world, s_view_projection);
    for (int i = 0; i < 4; i++) /* what is inside is above 0 in all five */
    {
        const float x = m[i * 4], y = m[i * 4 + 1], w = m[i * 4 + 3];
        const float v[5] = {w - x, w + x, w - y, w + y, w};
        for (int k = 0; k < 5; k++)
        {
            side[k][i] = v[k];
            if (i < 3) wide[k][i] = fabsf(v[k]);
        }
    }
    int n = 0, at = 0;
    for (const Static::Group &g : Groups(s, base, first_index, index_count))
    {
        bool out_of_sight = false;
        for (int k = 0; k < 5 && !out_of_sight; k++)
        {
            const float *a = side[k], *b = wide[k];
            const float far = a[0] * g.mid[0] + a[1] * g.mid[1] + a[2] * g.mid[2] + a[3];
            const float half = b[0] * g.half[0] + b[1] * g.half[1] + b[2] * g.half[2];
            out_of_sight = far + half * 1.001f + 0.01f < 0.0f;
        }
        const int to = std::min(at + kGroup, index_count);
        for (; !out_of_sight && at < to; at++)
        {
            out[n++] = (uint16_t)(in[at] + base - origin);
        }
        at = to;
    }
    return n;
}

void GfxNowStaticDraw(GfxTex *t, const float *world, unsigned id, int first_vertex, int vertex_count,
                      int first_index, int index_count, const uint8_t *colours, int origin)
{
    if (!s_in_frame || !s_camera || colours == nullptr)
    {
        return;
    }
    LightLock_Lock(&s_static_lock);
    const auto found = s_static.find(id);
    Static *const found_mesh = found == s_static.end() ? nullptr : &found->second;
    LightLock_Unlock(&s_static_lock);
    if (found_mesh == nullptr || first_vertex < 0 || vertex_count <= 0 || first_index < 0 ||
        index_count <= 0 || first_vertex + vertex_count > found_mesh->vertex_count ||
        first_index + index_count > found_mesh->index_count)
    {
        return;
    }
    if (s_fast & GFX_NO_ROOMS) return;
    if ((s_fast & GFX_NO_ROOM_TEX) && t != nullptr && t->kind == 0) t = nullptr;
    Static &s = *found_mesh;
    s_noted++;
    uint16_t *const own = s_room_idx[s_buffer];
    if (origin >= 0 && origin <= first_vertex && (s_fast & (GFX_JOIN | GFX_CULL)) != 0 && !s_saving &&
        own != nullptr && s_room_idx_used + index_count <= kRoomIdx)
    {
        uint16_t *const idx = own + s_room_idx_used;
        const int n = RoomIndices(s, world, origin, first_index, index_count, idx);
        if (n <= 0)
        {
            return; /* none of it is in the picture */
        }
        s_room_idx_used += n;
        s_tris += n / 3;
        const GfxStaticVtx *const v = s.vertices + origin;
        const uint8_t *const c = colours - (first_vertex - origin) * 4;
        if (Same3D(t, world) && Joins(false, v, c, idx, n))
        {
            return;
        }
        Begin3D(t, world);
        C3D_BufInfo *buf = C3D_GetBufInfo();
        BufInfo_Init(buf);
        BufInfo_Add(buf, v, sizeof(GfxStaticVtx), 2, 0x10);
        BufInfo_Add(buf, c, 4, 1, 0x2);
        if (s_lit)
        {
            BufInfo_Add(buf, s.normals + origin * 4, 4, 1, 0x3);
        }
        DrawIndexed(false, v, c, idx, n);
        return;
    }
    s_tris += index_count / 3;
    /* The indices count from the mesh's first vertex; the chip is given the
     * span's own start, so take that off them, once. */
    int &off = s.rebased[first_index];
    if (off != first_vertex)
    {
        for (int i = 0; i < index_count; i++)
        {
            const int k = s.indices[first_index + i] + off - first_vertex;
            s.indices[first_index + i] = (uint16_t)(k >= 0 && k < vertex_count ? k : 0);
        }
        off = first_vertex;
        Clean(s.indices + first_index, index_count * 2);
    }
    Begin3D(t, world);
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, s.vertices + first_vertex, sizeof(GfxStaticVtx), 2, 0x10);
    BufInfo_Add(buf, colours, 4, 1, 0x2);
    if (s_lit)
    {
        BufInfo_Add(buf, s.normals + first_vertex * 4, 4, 1, 0x3);
    }
    s_join.count = nullptr;
    C3D_DrawElements(GPU_TRIANGLES, index_count, C3D_UNSIGNED_SHORT, s.indices + first_index);
    s_sent++;
    if (s_saving)
    {
        SaveDraw(2, t, s_next, world, s.vertices + first_vertex, sizeof(GfxStaticVtx), vertex_count,
                 s.indices + first_index, index_count, s_lit ? s.normals + first_vertex * 4 : nullptr,
                 colours);
    }
}

void GfxStaticDraw(GfxTex *t, const float *world, unsigned id, int first_vertex, int vertex_count,
                   int first_index, int index_count, const uint8_t *colours)
{
    if (!g_rec || colours == nullptr)
    {
        return;
    }
    GfxMark3D(t);
    StaticCall *c = (StaticCall *)DrawCoreAlloc(ExecStaticDraw, sizeof(StaticCall));
    *c = {t, colours, id, first_vertex, vertex_count, first_index, index_count, world != nullptr, {}};
    if (world != nullptr)
    {
        memcpy(c->world, world, sizeof(c->world));
    }
    DrawCoreSend(0);
}

/* 16-bit texels: half the memory and half the bytes for the chip to fetch.  A
 * picture that is opaque keeps 5-6-5 bits of colour, one with holes 5-5-5 and
 * the hole, one with shades of see-through 4 of everything.  The dark scenes are
 * brightened afterwards, which would show the steps as bands, so the last bit
 * is dithered. */
static unsigned s_formats[3];

void GfxTexCounts(unsigned n[3])
{
    for (int i = 0; i < 3; i++) n[i] = s_formats[i];
}

static inline uint32_t Cut(uint32_t v, int bits, uint32_t dither)
{
    /* 0 stays 0 and 255 stays the top value */
    return (v - (v >> bits) + (dither >> (bits - 4))) >> (8 - bits);
}

/* A picture at half its size: each four averaged, weighted by opacity so edges
 * stay clean. */
static void Halve(uint32_t *out, const uint32_t *in, int w, int h)
{
    for (int y = 0; y < h / 2; y++)
    {
        for (int x = 0; x < w / 2; x++)
        {
            const uint32_t *p = in + 2 * y * w + 2 * x;
            const uint32_t  q[4] = {p[0], p[1], p[w], p[w + 1]};
            uint32_t        v;
            if ((q[0] & q[1] & q[2] & q[3]) >> 24 == 0xff)
            {
                /* All solid: a plain average, two channels at a time. */
                const uint32_t rb = (q[0] & 0xff00ff) + (q[1] & 0xff00ff) + (q[2] & 0xff00ff) +
                                    (q[3] & 0xff00ff);
                const uint32_t g = (q[0] & 0xff00) + (q[1] & 0xff00) + (q[2] & 0xff00) +
                                   (q[3] & 0xff00);
                v = ((rb >> 2) & 0xff00ff) | ((g >> 2) & 0xff00) | 0xff000000u;
            }
            else
            {
                uint32_t r = 0, g = 0, b = 0, a = 0;
                for (uint32_t c : q)
                {
                    const uint32_t ca = c >> 24;
                    r += (c & 0xff) * ca;
                    g += ((c >> 8) & 0xff) * ca;
                    b += ((c >> 16) & 0xff) * ca;
                    a += ca;
                }
                v = a != 0 ? (r / a) | ((g / a) << 8) | ((b / a) << 16) | ((a / 4) << 24) : 0;
            }
            out[y * (w / 2) + x] = v;
        }
    }
}

/* Into the chip's 8x8 tiles and 16-bit colours (or 32-bit). */
static void Encode(void *to, const uint32_t *texel, int cw, int ch, int sw, int kind, bool small)
{
    static const uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    u16 *out = (u16 *)to;
    for (int y = 0; y < ch; y++)
    {
        const uint32_t row = (uint32_t)(y >> 3) * (sw >> 3);
        for (int x = 0; x < cw; x++)
        {
            const uint32_t p = texel[y * cw + x], d = kBayer[y & 3][x & 3];
            const uint32_t r = p & 0xff, g = (p >> 8) & 0xff, b = (p >> 16) & 0xff, a = p >> 24;
            uint32_t v;
            if (kind == 0)
            {
                v = (Cut(r, 5, d) << 11) | (Cut(g, 6, d) << 5) | Cut(b, 5, d);
            }
            else if (kind == 1)
            {
                v = (Cut(r, 5, d) << 11) | (Cut(g, 5, d) << 6) | (Cut(b, 5, d) << 1) | (a >> 7);
            }
            else
            {
                v = (Cut(r, 4, d) << 12) | (Cut(g, 4, d) << 8) | (Cut(b, 4, d) << 4) | ((a + 8) / 17);
            }
            const uint32_t at = (row + (x >> 3)) * 64 + Morton(x & 7, y & 7);
            if (small)
            {
                out[at] = (u16)v;
            }
            else
            {
                ((uint32_t *)out)[at] = __builtin_bswap32(p);
            }
        }
    }
}

bool GfxTexCreate(GfxTex *t, const uint32_t *rgba, int w, int h)
{
    if (rgba == nullptr || w <= 0 || h <= 0 || w > 1024 || h > 1024)
    {
        return false;
    }
    /* The picture is shown at half the PS2's size.  With the .cia's memory a
     * texture is kept whole, with smaller and smaller copies for the chip to
     * choose from; else halved, a quarter of the memory, as it was. */
    const bool big = w >= 16 && h >= 16;
    const bool full = big && s_room_for_full && linearSpaceFree() > kKeepFree;
    const bool half = big && !full;
    int        cw = half ? w / 2 : w, ch = half ? h / 2 : h;
    const int  sw = cw < 8 ? 8 : cw, sh = ch < 8 ? 8 : ch;
    uint32_t  *texel = (uint32_t *)malloc((size_t)cw * ch * 4);
    if (texel == nullptr)
    {
        return false;
    }
    if (half)
    {
        Halve(texel, rgba, w, h);
    }
    else
    {
        memcpy(texel, rgba, (size_t)w * h * 4);
    }
    bool opaque = true, holes_only = true;
    for (int i = 0; i < cw * ch; i++)
    {
        const uint32_t a = texel[i] >> 24;
        if (a < 0xf8)
        {
            opaque = false;
            if (a >= 8)
            {
                holes_only = false;
                break;
            }
        }
    }
    /* The smaller copies have soft edges, which one bit of opacity cannot hold. */
    if (full)
    {
        holes_only = false;
    }
    const bool          small = s_tex16 != 0;
    const int           kind = opaque ? 0 : holes_only ? 1 : 2;
    const GPU_TEXCOLOR  format = !small      ? GPU_RGBA8
                                 : kind == 0 ? GPU_RGB565
                                 : kind == 1 ? GPU_RGBA5551
                                             : GPU_RGBA4;
    uint32_t            crc = 2166136261u;
    for (int i = 0; i < w * h; i++)
    {
        crc = (crc ^ rgba[i]) * 16777619u;
    }
    C3D_Tex *tex = (C3D_Tex *)malloc(sizeof(C3D_Tex));
    if (tex == nullptr || !(full ? C3D_TexInitMipmap(tex, (u16)sw, (u16)sh, format)
                                 : C3D_TexInit(tex, (u16)sw, (u16)sh, format)))
    {
        free(tex);
        free(texel);
        return false;
    }
    t->tex = tex;
    const uint32_t bytes = C3D_TexCalcTotalSize(tex->size, tex->maxLevel);
    for (int level = 0; level <= tex->maxLevel; level++)
    {
        if (level > 0)
        {
            Halve(texel, texel, cw, ch); /* in place: it writes behind what it reads */
            cw /= 2;
            ch /= 2;
        }
        u32   size;
        void *out = C3D_Tex2DGetImagePtr(tex, level, &size);
        memset(out, 0, size);
        Encode(out, texel, cw, ch, sw >> level, kind, small);
    }
    free(texel);
    s_formats[kind]++;
    C3D_TexFlush(tex);
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)tex->data, bytes);
    C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
    if (full)
    {
        C3D_TexSetFilterMipmap(tex, GPU_NEAREST);
    }
    t->levels = tex->maxLevel;
    t->uscale = 1.0f / (float)(w < 8 ? 8 : w);
    t->vscale = 1.0f / (float)(h < 8 ? 8 : h);
    t->bytes = bytes;
    t->last_frame = g_frame;
    t->crc = crc;
    t->w = (uint16_t)w;
    t->h = (uint16_t)h;
    t->kind = (uint8_t)kind;
    if (s_tex_said < 400)
    {
        s_tex_said++;
        VitaLog("tex %dx%d %08x k%d %d-bit", w, h, (unsigned)crc, kind, small ? 16 : 32);
    }
    return true;
}

void GfxTexDestroy(GfxTex *t)
{
    C3D_TexDelete((C3D_Tex *)t->tex);
    free(t->tex);
    t->tex = nullptr;
}
