/*
 * The 3DS renderer: miopan_renderer.h on citro3d (see gfx_3ds.h).
 *
 * Stage 1 draws the flat layer -- title, menus, text.  The 3D calls still do
 * only the CPU work of the game's Vita "null renderer", which this grew from.
 */
#include "vita_port.h"

#include "../game/zero_rom/zero2np/src/miopan/gs/miopan_gs_c.h"
#include "../game/zero_rom/zero2np/src/miopan/io/miopan_input.h"
#include "../game/zero_rom/zero2np/src/miopan/miopan_config.h"
#include "../game/zero_rom/zero2np/src/miopan/miopan_profiler.h"
#include "../game/zero_rom/zero2np/src/miopan/rendering/miopan_renderer.h"
#include "../game/zero_rom/zero2np/src/miopan/rendering/miopan_video.h"

#include <SDL3/SDL.h>

#include <psp2/kernel/processmgr.h>

#include "gfx_3ds.h"
#include "present_3ds.h"
#include "stream_3ds.h"
#include "vita_lit.h"

#include <math.h>
#include <stddef.h>
#include <cstring>
#include <map>
#include <unordered_map>
#include <vector>

extern "C" float PortFillLight(void); /* port/main_3ds.cpp */
int port_report; /* 1 asked for, 2 this picture is being listed, 3 only its doors are looked at, below 0: written, its number */
/* While a picture is listed: pieces of the thing being drawn, and their brightest colour. */
extern "C" { int port_pieces, port_skipped, port_bright; }
namespace
{
constexpr float kLogicalWidth = 640.0f;
constexpr float kLogicalHeight = 448.0f;

} // namespace
extern "C" void    PortMovieDue(void);     /* movie_vita.cpp */
extern "C" GfxTex *PortMovieTexture(void); /* movie_3ds.cpp */
namespace
{
struct Texture
{
    GfxTex gfx;
    bool   pinned; /* the game holds it and no longer sends its pixels */
};
/* Linear memory that may be tied up that way; the rest stays evictable. */
constexpr uint32_t kMaxPinnedBytes = 5 * 1024 * 1024;
uint32_t           s_pinned_bytes;
unsigned           s_dropped;
struct Tex0Entry
{
    Texture *texture;
    int      addr, size;
};
std::unordered_map<uint64_t, Texture>   s_textures;  /* by content hash      */
std::unordered_map<uint64_t, Tex0Entry> s_tex0;      /* by TEX0 register     */

struct Resident
{
    uint32_t vertices, indices, bytes;
};
std::unordered_map<unsigned int, Resident> s_resident;
unsigned int                               s_next_resident = 1;

VitaFrameCounts    s_frame;
VitaRendererTotals s_totals;
std::vector<float> s_vertex_stream;
std::vector<unsigned int> s_index_stream;
unsigned int       s_stream_token, s_stream_open;
unsigned long long s_frame_index;

int s_lighting_mode, s_resident_meshes = 1, s_resident_textures = 1,
    s_indexed_streams = 1, s_shadow_filter, s_film_grain = 1, s_msaa, s_aniso,
    s_upscale, s_smooth2d, s_smoothing, s_hdr_mode, s_vsync, s_window_mode,
    s_gpu_backend, s_pause_bg, s_mute_bg, s_extra_presents, s_interp,
    s_geo_interp, s_render_mode, s_aspect_mode;
float s_aspect_ratio, s_render_scale = 1.0f, s_alpha_sharpen, s_alpha_cutoff,
      s_paper_white, s_peak, s_hdr_strength, s_hdr_knee, s_grade[4] = {0, 1, 1, 1},
      s_finder[4];
int          s_finder_enable;
unsigned int s_debug_flags;
int          s_caster_depth, s_receiver_depth;

void EnsureSettings()
{
    static bool loaded;
    if (!loaded)
    {
        loaded = true;
        MioPan_ConfigLoad();
        MioPan_ConfigApply();
        /* The title as the PS2 drew it, not the PC port's live 3D room behind it. */
        miopan_config.title.backdrop = MIOPAN_TITLE_BACKDROP_CLASSIC;
        s_vertex_stream.reserve(512 * 1024);
    }
}

/* Drops the texture drawn longest ago, never one the screen may still be reading. */
bool EvictOne(uint32_t unused_for = 3)
{
    auto victim = s_textures.end();
    for (auto it = s_textures.begin(); it != s_textures.end(); ++it)
    {
        if (!it->second.pinned && it->second.gfx.last_frame + unused_for <= GfxFrame() &&
            (victim == s_textures.end() || it->second.gfx.last_frame < victim->second.gfx.last_frame))
        {
            victim = it;
        }
    }
    if (victim == s_textures.end())
    {
        return false;
    }
    for (auto it = s_tex0.begin(); it != s_tex0.end();)
    {
        it = it->second.texture == &victim->second ? s_tex0.erase(it) : ++it;
    }
    GfxTexDestroy(&victim->second.gfx);
    s_textures.erase(victim);
    return true;
}

void ForgetCopied(int addr);

void InvalidateRange(int addr, int size, void *)
{
    ForgetCopied(addr);
    for (auto it = s_tex0.begin(); it != s_tex0.end();)
    {
        if (addr < it->second.addr + it->second.size &&
            it->second.addr < addr + size)
        {
            it = s_tex0.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

Texture *GetTexture(const sceGsTex0 *tex0)
{
    if (tex0 == nullptr)
    {
        return nullptr;
    }
    if (MioPan_GsHasPendingUploads() != 0)
    {
        MioPanProfileScope scope(MIOPAN_PROFILE_TEXTURE_INVALIDATE);
        MioPan_GsConsumePendingUploads(InvalidateRange, nullptr);
    }

    uint64_t value = 0;
    memcpy(&value, tex0, sizeof(value));
    const auto found = s_tex0.find(value);
    if (found != s_tex0.end())
    {
        return found->second.texture;
    }

    MioPanProfileScope scope(MIOPAN_PROFILE_TEXTURE_MISS);
    const uint64_t hash = MioPan_GetTextureHash((sceGsTex0 *)tex0);
    if (hash == 0)
    {
        return nullptr;
    }
    auto cached = s_textures.find(hash);
    if (cached == s_textures.end())
    {
        const uint32_t *rgba =
            (const uint32_t *)MioPan_GsDownloadTexture((sceGsTex0 *)tex0, nullptr);
        if (rgba == nullptr)
        {
            return nullptr;
        }
        /* Before room runs short, not after: pictures of rooms left behind. */
        while (GfxCanSharp() && GfxFreeMemory() < 10u * 1024 * 1024 && EvictOne(90))
        {
            s_dropped++;
        }
        Texture made{};
        while (!GfxTexCreate(&made.gfx, rgba, 1 << tex0->TW, 1 << tex0->TH))
        {
            if (!EvictOne())
            {
                static int said;
                if (said++ < 4)
                {
                    VitaLog("gfx: no memory for a %dx%d texture", 1 << tex0->TW, 1 << tex0->TH);
                }
                return nullptr;
            }
        }
        cached = s_textures.emplace(hash, made).first;
        static unsigned said;
        if (said < 400)
        {
            said++;
            VitaLog(" ^ tbp %x tbw %u psm %x cbp %x cpsm %x hash %08x%08x", (unsigned)tex0->TBP0,
                    (unsigned)tex0->TBW, (unsigned)tex0->PSM, (unsigned)tex0->CBP,
                    (unsigned)tex0->CPSM, (unsigned)(hash >> 32), (unsigned)hash);
        }
    }
    Tex0Entry entry{&cached->second, 0, 0};
    MioPan_GetTextureGsRegion((sceGsTex0 *)tex0, &entry.addr, &entry.size);
    if (entry.size > 0)
    {
        s_tex0[value] = entry;
    }
    return &cached->second;
}

void Push(const float *src, size_t count)
{
    if (src != nullptr)
    {
        s_vertex_stream.insert(s_vertex_stream.end(), src, src + count);
    }
}

void Draw2D(const sceGsTex0 *tex0, const float *xy, int vertices)
{
    GetTexture(tex0);
    Push(xy, (size_t)vertices * 2);
    s_frame.draws2d++;
    s_frame.vertices2d += vertices;
}

void Draw3D(const sceGsTex0 *tex0, const float *positions, int stride,
            int vertices)
{
    Push(positions, (size_t)vertices * stride);
    s_frame.draws3d++;
    s_frame.vertices3d += vertices;
}

sceGsTex0 s_font[4];
int       s_font_bank;
bool      s_font_set;

/* A texture that is the PS2's own picture (screen effects): nothing to sample yet. */
struct Copied
{
    unsigned addr, width; int start; bool live;
    GfxTex  *shot;            /* what it looked like, if kept */
    int      w, h, columns;   /* the size the game believes it has; ours */
    bool     owed;            /* asked for in a step not drawn: the newest picture will do */
} s_copied[8];

/* The page that carries a picture into the next step, for its motion trail. */
constexpr unsigned kTrail = 0x3aa0;
int s_trail_wanted;

void NoteCopied(unsigned addr, int width, GfxTex *shot = nullptr, int height = 448, int columns = 800)
{
    MioPan_GsConsumePendingUploads(InvalidateRange, nullptr);
    sceGsTex0 t{};
    t.TBP0 = addr;
    t.TBW = width / 64;
    t.TW = 9;
    t.TH = 8;
    Copied *to = nullptr;
    for (Copied &c : s_copied)
    {
        if (c.live && c.addr == addr)
        {
            to = &c;
            break;
        }
        if (!c.live && to == nullptr)
        {
            to = &c;
        }
    }
    if (to == nullptr)
    {
        to = &s_copied[0];
    }
    int size = 0;
    *to = {addr, (unsigned)width / 64, 0, true, shot, width, height, columns};
    MioPan_GetTextureGsRegion(&t, &to->start, &size);
}

Copied *FindCopied(unsigned addr)
{
    for (Copied &c : s_copied)
    {
        if (c.live && c.addr == addr)
        {
            return &c;
        }
    }
    return nullptr;
}

/* A copy of the screen the game samples as a texture, when it was kept. */
const Copied *KeptCopy(const sceGsTex0 *t)
{
    if (t->PSM != 0 && t->PSM != 1)
    {
        return nullptr;
    }
    Copied *c = FindCopied(t->TBP0);
    if (c != nullptr && c->addr == kTrail && c->width == t->TBW && GfxRecording())
    {
        s_trail_wanted = 60; /* drawn pictures: keep on copying it that long */
    }
    if (c != nullptr && c->owed && c->width == t->TBW && GfxRecording())
    {
        c->owed = false;
        c->shot = GfxShotLast(0, &c->columns);
    }
    return c != nullptr && c->shot != nullptr && c->width == t->TBW && t->TBW != 10 ? c : nullptr;
}

/* Which live copies are still wanted by some page. */
unsigned ShotsInUse(unsigned but)
{
    unsigned used = 0;
    for (const Copied &c : s_copied)
    {
        const int i = c.live && c.addr != but ? GfxShotIndex(c.shot) : -1;
        if (i >= 0)
        {
            used |= 1u << i;
        }
    }
    return used;
}

bool IsScreenCopy(const sceGsTex0 *t)
{
    if (t->PSM == 0 || t->PSM == 1)
    {
        for (const Copied &c : s_copied)
        {
            if (c.live && c.addr == t->TBP0 && c.width == t->TBW)
            {
                return true;
            }
        }
    }
    /* 640 wide in full colour is the PS2's own screen, or a movie's page, which
     * nothing fills here yet: room pictures lie there and showed as coloured blocks. */
    return t->TBW == 10 && (t->PSM == 0 || t->PSM == 1);
}

/* A real picture sent to the same place. */
void ForgetCopied(int addr)
{
    for (Copied &c : s_copied)
    {
        c.live = c.live && c.start != addr;
    }
}

/* 640x448 -> the 320x240 picture in the middle of the 400x240 screen. */
inline float ScreenX(float x) { return 40.0f + x * (320.0f / kLogicalWidth); }
inline float ScreenY(float y) { return y * (240.0f / kLogicalHeight); }
inline uint8_t Byte(int v) { return (uint8_t)(v > 255 ? 255 : v); }
unsigned s_particles_drawn;

unsigned long long s_alpha_now = 0x44; /* the GS blend register */

/* Textured: r, g, b on the GS scale (128 = unchanged), a likewise. */
GfxVtx TexVertex(const float *xy, float u, float v, int r, int g, int b, int a)
{
    return {ScreenX(xy[0]), ScreenY(xy[1]), 0.5f, u, 1.0f - v,
            (uint8_t)r, (uint8_t)g, (uint8_t)b, Byte(a * 255 / 128)};
}
GfxVtx FlatVertex(const float *xy, const unsigned char *c)
{
    return {ScreenX(xy[0]), ScreenY(xy[1]), 0.5f, 0.0f, 0.0f, c[0], c[1], c[2],
            Byte(c[3] * 255 / 128)};
}

/* One from a copy of the screen: fu, fv are parts of the whole 640x448 frame.  The
 * copy lies on its side, its first row the screen's left edge, its first dot the
 * bottom one. */
GfxVtx ShotVertex(const Copied &c, const float *xy, float fu, float fv, int r, int g, int b, int a)
{
    return TexVertex(xy, 240.0f * (1.0f - fv) / 256.0f,
                     (40.0f + 320.0f * fu) * (float)(c.columns / 400) / 1024.0f, r, g, b, a);
}

/* xy: top left, top right, bottom left, bottom right corners; uv in texels. */
void TexturedQuad(const sceGsTex0 *tex0, const float *xy, const float *uv, int r, int g, int b,
                  int a, uint64_t clamp)
{
    if (!GfxRecording() || tex0 == nullptr || xy == nullptr || uv == nullptr)
    {
        return;
    }
    if (MioPan_VideoIsLive() && (tex0->PSM == 0 || tex0->PSM == 1) &&
        (int)tex0->TBP0 == MioPan_VideoGsAddr())
    {
        PortMovieDue();
        GfxTex *film = PortMovieTexture();
        GfxVtx *v = film ? GfxTriangles(film, false, false, 6, 0) : nullptr;
        static const int order[6] = {0, 1, 2, 2, 1, 3};
        for (int i = 0; v != nullptr && i < 6; i++)
        {
            const int k = order[i];
            v[i] = TexVertex(xy + k * 2, uv[k * 2] * film->uscale, uv[k * 2 + 1] * film->vscale, r,
                             g, b, a);
        }
        return;
    }
    if (const Copied *c = KeptCopy(tex0))
    {
        GfxVtx *v = GfxTriangles(c->shot, false, false, 6, 0);
        static const int order[6] = {0, 1, 2, 2, 1, 3};
        for (int i = 0; v != nullptr && i < 6; i++)
        {
            const int k = order[i];
            v[i] = ShotVertex(*c, xy + k * 2, uv[k * 2] / c->w, uv[k * 2 + 1] / c->h, r, g, b, a);
        }
        return;
    }
    if (IsScreenCopy(tex0))
    {
        return;
    }
    Texture *t = GetTexture(tex0);
    if (t == nullptr)
    {
        return;
    }
    GfxVtx *v = GfxTriangles(&t->gfx, (clamp & 3) == 0, ((clamp >> 2) & 3) == 0, 6, 0);
    static const int order[6] = {0, 1, 2, 2, 1, 3};
    for (int i = 0; v != nullptr && i < 6; i++)
    {
        const int k = order[i];
        v[i] = TexVertex(xy + k * 2, uv[k * 2] * t->gfx.uscale, uv[k * 2 + 1] * t->gfx.vscale, r, g,
                         b, a);
    }
}
/* ---- 3D --------------------------------------------------------------- */

/* The mesh being collected: the game fills it triangle by triangle, or with
 * vertices and indices, then commits it. */
/* resize() leaves plain values unset: they are all written straight after. */
template <class T> struct Unset : std::allocator<T> {
    template <class U> struct rebind { using other = Unset<U>; };
    template <class U> void construct(U *p) noexcept { ::new ((void *)p) U; }
    template <class U, class A, class... B> void construct(U *p, A &&a, B &&...b)
    {
        ::new ((void *)p) U(std::forward<A>(a), std::forward<B>(b)...);
    }
};
struct MeshStream
{
    GfxTex               *tex;
    float                 us, vs; /* st -> texture coordinates */
    float                 world[16];
    bool                  has_world, indexed;
    std::vector<GfxVtx, Unset<GfxVtx>>     vertices;
    std::vector<uint32_t, Unset<uint32_t>> indices;
    bool                  lit;
    GfxLights             lights;
    std::vector<int8_t, Unset<int8_t>>     normals; /* 4 per vertex, when lit */
};
MeshStream s_mesh;
bool       s_camera_set;
float      s_view_projection[16]; /* row-vector, for culling */

/* Shadows (gfx_3ds.cpp).  A caster's shapes go to the outline map, whatever draws
 * them; a receiver comes by PortShadowReceive() only. */
bool  s_shadows_on = true, s_shadow_live; /* live: a map is being made or used */
bool  s_shadow_camera_kept;
float s_view_now[16], s_projection_now[16], s_shadow_view[16], s_shadow_projection[16];
float s_shadow_clip[16]; /* world -> the light's picture */
float s_shadow_plane[4], s_shadow_dark;
bool Casting() { return s_shadow_live && s_caster_depth > 0; }
bool MeshWanted()
{
    return GfxRecording() && s_camera_set && s_receiver_depth <= 0 && (s_caster_depth <= 0 || s_shadow_live);
}

/* The game's light image, in the order the shader takes it. */
void FillLights(GfxLights *out, const MioPanLightState &in)
{
    int   n = 0;
    auto  add = [&](const float (*a)[4]) {
        memcpy(out->reg[n], a, 3 * 4 * sizeof(float));
        n += 3;
    };
    memcpy(out->reg[n], in.ambient, sizeof(in.ambient));
    /* What no lamp reaches is true black, and brightening leaves it so while all
     * round it lifts: black pieces.  A little light everywhere instead. */
    const float fill = PortFillLight();
    for (int i = 0; i < 3; i++)
    {
        out->reg[n][i] += fill;
    }
    n++;
    add(in.directional_diffuse_dir);
    add(in.directional_specular_dir);
    add(in.directional_diffuse);
    add(in.directional_specular);
    add(in.spot_position);
    add(in.spot_direction);
    add(in.spot_diffuse);
    add(in.spot_specular);
    add(in.spot_params);
    add(in.point_position);
    add(in.point_diffuse);
    add(in.point_specular);
    add(in.point_params);
    /* A kind of light that is enabled but has no colour adds nothing: tell the
     * chip to skip it, rather than work it out for every vertex. */
    auto coloured = [&](int diffuse, int specular) {
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 3; k++)
                if (out->reg[diffuse + i][k] != 0.0f || out->reg[specular + i][k] != 0.0f) return true;
        return false;
    };
    out->spot = (in.config[0] & 1) && coloured(19, 22);
    out->point = (in.config[0] & 2) && coloured(31, 34);
    /* The chip's numbers have no room for infinities or NaNs. */
    for (int i = 0; i < GFX_LIGHT_REGS; i++)
    {
        for (int c = 0; c < 4; c++)
        {
            if (NotFinite(&out->reg[i][c]))
            {
                out->reg[i][c] = 0.0f;
            }
        }
    }
}

/* One span of a room, for the drawing core. */
struct RoomJob
{
    GfxTex         *tex;
    uint8_t        *colours;
    unsigned        mesh;
    int             first_vertex, vertex_count, first_index, index_count, lit, has_world, ready, origin, lamps; /* lamps: new ones; else the last job's stand */
    float           world[16];
    MioPanLightState lights;
    float           rgba[1][4]; /* vertex_count of them */
};

void DrawRoom(void *what)
{
    const RoomJob &job = *(const RoomJob *)what;
    uint8_t       *colours = job.colours;
    for (int i = 0; !job.ready && i < job.vertex_count; i++)
    {
        const float *c = job.rgba[0] + i * 4;
        colours[i * 4 + 0] = MeshByte<255>(&c[0]);
        colours[i * 4 + 1] = MeshByte<255>(&c[1]);
        colours[i * 4 + 2] = MeshByte<255>(&c[2]);
        colours[i * 4 + 3] = MeshByte<510>(&c[3]);
    }
    static GfxLights filled;
    if (job.lit && job.lamps)
    {
        FillLights(&filled, job.lights);
    }
    GfxNowSetLights(job.lit ? &filled : nullptr);
    GfxNowStaticDraw(job.tex, job.has_world ? job.world : nullptr, job.mesh, job.first_vertex,
                     job.vertex_count, job.first_index, job.index_count, colours, job.origin);
}

/* A normal as four signed bytes; only its direction matters. */
inline void FillVertex(GfxVtx &v, const MioPanMeshVertexInput &in, float us, float vs)
{
    v.x = in.position[0];
    v.y = in.position[1];
    v.z = in.position[2];
    v.u = in.s * us;
    v.v = 1.0f - in.t * vs;
    if (in.rgb != nullptr)
    {
        v.r = MeshByte<255>(&in.rgb[0]);
        v.g = MeshByte<255>(&in.rgb[1]);
        v.b = MeshByte<255>(&in.rgb[2]);
    }
    else
    {
        v.r = v.g = v.b = 128;
    }
    v.a = MeshByte<510>(&in.alpha);
}

/* Room for the whole run once, then written in place. */
void PushVertices(const MioPanMeshVertexInput *in, int count)
{
    const size_t base = s_mesh.vertices.size();
    s_mesh.vertices.resize(base + count);
    GfxVtx     *v = s_mesh.vertices.data() + base;
    const float us = s_mesh.us, vs = s_mesh.vs;
    for (int i = 0; i < count; i++)
    {
        FillVertex(v[i], in[i], us, vs);
    }
    if (s_mesh.lit)
    {
        s_mesh.normals.resize((base + count) * 4);
        int8_t *n = s_mesh.normals.data() + base * 4;
        for (int i = 0; i < count; i++)
        {
            PackNormal(n + i * 4, in[i].normal);
        }
    }
}

/* The texture a 3D draw names, and how its st map onto ours. */
/* A 3D shape whose picture we do not have is painted flat: a suspect for the
 * black shapes, so the log names each kind once. */
void NoteBareMesh(const sceGsTex0 *tex0)
{
    static uint64_t seen[24];
    static int      n;
    uint64_t        value;
    memcpy(&value, tex0, sizeof(value));
    for (int i = 0; i < n; i++)
    {
        if (seen[i] == value)
        {
            return;
        }
    }
    if (n < 24)
    {
        seen[n++] = value;
        VitaLog("3d shape without a picture: %s, tbp %x tbw %u psm %x %ux%u",
                IsScreenCopy(tex0) ? "a copy of the screen" : "texture not made",
                (unsigned)tex0->TBP0, (unsigned)tex0->TBW, (unsigned)tex0->PSM,
                1u << tex0->TW, 1u << tex0->TH);
    }
}

GfxTex *MeshTexture(const sceGsTex0 *tex0, const void *held, float *us, float *vs)
{
    Texture *t = (Texture *)held;
    if (t == nullptr && tex0 != nullptr && !IsScreenCopy(tex0))
    {
        t = GetTexture(tex0);
    }
    *us = *vs = 1.0f;
    if (t == nullptr)
    {
        if (tex0 != nullptr)
        {
            NoteBareMesh(tex0);
        }
        return nullptr;
    }
    if (tex0 == nullptr)
    {
        return &t->gfx;
    }
    *us = (float)(1 << tex0->TW) * t->gfx.uscale;
    *vs = (float)(1 << tex0->TH) * t->gfx.vscale;
    return &t->gfx;
}

unsigned int OpenStream(const sceGsTex0 *tex0, const float *local_world, bool indexed,
                        const void *held, const MioPanLightState *lights)
{
    if (s_stream_open != 0 || !MeshWanted())
    {
        return 0;
    }
    s_mesh.tex = MeshTexture(tex0, held, &s_mesh.us, &s_mesh.vs);
    s_mesh.has_world = local_world != nullptr;
    if (s_mesh.has_world)
    {
        memcpy(s_mesh.world, local_world, sizeof(s_mesh.world));
    }
    s_mesh.lit = lights != nullptr;
    if (s_mesh.lit)
    {
        FillLights(&s_mesh.lights, *lights);
    }
    s_mesh.normals.clear();
    s_mesh.indexed = indexed;
    s_mesh.vertices.clear();
    s_mesh.indices.clear();
    s_stream_open = ++s_stream_token != 0 ? s_stream_token : ++s_stream_token;
    return s_stream_open;
}

void DrawStream()
{
    MioPanProfileScope scope(MIOPAN_PROFILE_RENDERER_RECORD);
    const size_t n = s_mesh.vertices.size();
    const size_t count = s_mesh.indexed ? s_mesh.indices.size() : n;
    if (n == 0 || count == 0 || n > 65535)
    {
        return;
    }
    GfxVtx   *v;
    uint16_t *idx;
    int8_t   *normals;
    int       base;
    const bool lit = s_mesh.lit && !Casting();
    if (!GfxMeshAlloc((int)n, (int)count, lit, &v, &idx, &normals, &base))
    {
        return;
    }
    memcpy(v + base, s_mesh.vertices.data(), n * sizeof(GfxVtx));
    for (size_t i = 0; i < count; i++)
    {
        const uint32_t k = s_mesh.indexed ? s_mesh.indices[i] : (uint32_t)i;
        idx[i] = (uint16_t)(base + (k < n ? k : 0));
    }
    if (Casting())
    {
        GfxShadowCast(s_mesh.has_world ? s_mesh.world : nullptr, v, idx, (int)count);
        return;
    }
    if (lit)
    {
        if (s_mesh.normals.size() != n * 4)
        {
            return;
        }
        memcpy(normals + base * 4, s_mesh.normals.data(), n * 4);
    }
    GfxSetLights(s_mesh.lit ? &s_mesh.lights : nullptr);
    GfxDrawMesh(s_mesh.tex, s_mesh.has_world ? s_mesh.world : nullptr, v, idx, (int)count,
                normals);
    s_frame.draws3d++;
    s_frame.vertices3d += n;
}
} // namespace

bool PortStreamBegin(PortStream *s, const void *tex0, const void *held, int vertices, int indices,
                     bool lit)
{
    if (s_stream_open != 0 || !MeshWanted())
    {
        return false;
    }
    if (Casting()) /* an outline: no picture, no light */
    {
        s->tex = nullptr;
        s->us = s->vs = 0.0f;
        lit = false;
    }
    else
    {
        s->tex = MeshTexture((const sceGsTex0 *)tex0, held, &s->us, &s->vs);
    }
    return GfxMeshAlloc(vertices, indices, lit, &s->v, &s->idx, &s->normals, &s->base);
}

#ifdef PORT_VERIFY
void PortVerify(int what, bool same);
#endif
unsigned        port_lights_count = 1; /* up when the game's lamps are read again (miopan_graph3d.cpp) */
static unsigned kept_stamp = 1;
void PortStreamDraw(const PortStream *s, const float *world, const void *lights, int vertices,
                    int indices)
{
    MioPanProfileScope scope(MIOPAN_PROFILE_RENDERER_RECORD);
    if (Casting())
    {
        GfxShadowCast(world, s->v, s->idx, indices);
        return;
    }
    if (port_report >= 2)
    {
        port_pieces++;
        port_bright = 255; /* lit as it goes */
    }
    if (lights != nullptr)
    {
        /* The lamps' numbers stand while nothing wrote them (port_lights_count). */
        static GfxLights kept;
        static unsigned  count;
        static float     fill;
        const float      now = PortFillLight();
#ifdef PORT_VERIFY
        if (count == port_lights_count && fill == now)
        {
            static GfxLights fresh;
            FillLights(&fresh, *(const MioPanLightState *)lights);
            fresh.reg[7][3] = kept.reg[7][3]; /* no program reads it */
            PortVerify(2, memcmp(&fresh, &kept, sizeof(kept)) == 0);
        }
#endif
        if (count != port_lights_count || fill != now)
        {
            FillLights(&kept, *(const MioPanLightState *)lights);
            count = port_lights_count;
            fill = now;
            kept_stamp++;
        }
        GfxSetLightsStamped(&kept, kept_stamp);
    }
    else
    {
        GfxSetLights(nullptr);
    }
    GfxDrawMesh(s->tex, world, s->v, s->idx, indices, s->normals);
    s_frame.draws3d++;
    s_frame.vertices3d += (uint32_t)vertices;
}

/* Is a unit's box wholly off the screen?  1 = skip it, 0 = seen, -1 = unknown.
 * Skipping saves its lighting, which is the slow part. */
extern "C" int port_draw_all;
/* A box against planes, all at once: for each plane, how far the box's middle is
 * and how far it reaches from there.  The same answer as asking for its eight
 * corners.  The planes in a shape's own space are kept while its place stays. */
struct Sides
{
    bool     known, placed;
    unsigned view;
    float    world[16];
    int      n;
    float    at[6][4], reach[6][3];
};
static unsigned s_view_count = 1, s_shadow_count = 1; /* up with every new camera, or lamp */

static bool SidesKept(Sides &s, const float *world, unsigned view)
{
    if (s.known && s.view == view && s.placed == (world != nullptr) &&
        (world == nullptr || memcmp(s.world, world, sizeof(s.world)) == 0))
    {
        return true;
    }
    s.known = true;
    s.view = view;
    s.placed = world != nullptr;
    if (world != nullptr)
    {
        memcpy(s.world, world, sizeof(s.world));
    }
    s.n = 0;
    return false;
}
/* What is inside is not below 0; p in the world's space. */
static void AddSide(Sides &s, const float *p)
{
    float *const q = s.at[s.n];
    for (int i = 0; i < 4; i++)
    {
        const float *w = s.world + i * 4;
        q[i] = s.placed ? w[0] * p[0] + w[1] * p[1] + w[2] * p[2] + w[3] * p[3] : p[i];
    }
    for (int i = 0; i < 3; i++)
    {
        s.reach[s.n][i] = fabsf(q[i]);
    }
    s.n++;
}
static bool WhollyOut(const Sides &s, const float *b)
{
    const float x = (b[0] + b[3]) * 0.5f, y = (b[1] + b[4]) * 0.5f, z = (b[2] + b[5]) * 0.5f;
    const float rx = fabsf(b[3] - b[0]) * 0.5f, ry = fabsf(b[4] - b[1]) * 0.5f, rz = fabsf(b[5] - b[2]) * 0.5f;
    for (int i = 0; i < s.n; i++)
    {
        const float *a = s.at[i], *r = s.reach[i];
        if (a[0] * x + a[1] * y + a[2] * z + a[3] + r[0] * rx + r[1] * ry + r[2] * rz < 0.0f)
        {
            return true;
        }
    }
    return false;
}
#ifdef PORT_VERIFY
void PortVerify(int what, bool same)
{
    static unsigned n[4], bad[4];
    n[what]++;
    if (!same) bad[what]++;
    if (n[what] % 20000 == 0) VitaLog("verify %d: %u asked, %u differ", what, n[what], bad[what]);
}
static int OldUnitCulled(const float *world, const float *b)
{
    if (!s_camera_set || b == nullptr || port_draw_all != 0)
    {
        return -1;
    }
    float        m[16];
    const float *vp = s_view_projection;
    if (world != nullptr)
    {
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
    else
    {
        memcpy(m, vp, sizeof(m));
    }
    /* A plane every corner is outside of hides the box.  Depth runs 0 (far)
     * to w (near). */
    unsigned outside = 0x3f;
    for (int i = 0; i < 8 && outside != 0; i++)
    {
        const float x = b[(i & 1) ? 3 : 0], y = b[(i & 2) ? 4 : 1], z = b[(i & 4) ? 5 : 2];
        const float cx = x * m[0] + y * m[4] + z * m[8] + m[12];
        const float cy = x * m[1] + y * m[5] + z * m[9] + m[13];
        const float cz = x * m[2] + y * m[6] + z * m[10] + m[14];
        const float cw = x * m[3] + y * m[7] + z * m[11] + m[15];
        unsigned here = 0;
        if (cx > cw) here |= 1;
        if (cx < -cw) here |= 2;
        if (cy > cw) here |= 4;
        if (cy < -cw) here |= 8;
        if (cz > cw) here |= 16;
        if (cz < 0.0f) here |= 32;
        outside &= here;
    }
    return outside != 0 ? 1 : 0;
}
static bool OldShadowMisses(const float *world, const float *b)
{
    if (!s_shadow_live || s_shadow_dark <= 0.0f)
    {
        return true;
    }
    if (b == nullptr)
    {
        return false;
    }
    unsigned outside = 0x1f;
    for (int i = 0; i < 8 && outside != 0; i++)
    {
        const float l[3] = {b[(i & 1) ? 3 : 0], b[(i & 2) ? 4 : 1], b[(i & 4) ? 5 : 2]};
        float       w[3] = {l[0], l[1], l[2]};
        for (int k = 0; world != nullptr && k < 3; k++)
        {
            w[k] = l[0] * world[k] + l[1] * world[4 + k] + l[2] * world[8 + k] + world[12 + k];
        }
        const float *m = s_shadow_clip;
        const float cx = w[0] * m[0] + w[1] * m[4] + w[2] * m[8] + m[12];
        const float cy = w[0] * m[1] + w[1] * m[5] + w[2] * m[9] + m[13];
        const float cw = w[0] * m[3] + w[1] * m[7] + w[2] * m[11] + m[15];
        const float pz = w[0] * s_shadow_plane[0] + w[1] * s_shadow_plane[1] + w[2] * s_shadow_plane[2] +
                         s_shadow_plane[3];
        unsigned here = 0;
        if (cx > cw) here |= 1;
        if (cx < -cw) here |= 2;
        if (cy > cw) here |= 4;
        if (cy < -cw) here |= 8;
        if (pz < 0.0f) here |= 16;
        outside &= here;
    }
    return outside != 0;
}
#endif
int VitaUnitCulled(const float *world, const float *b)
{
    if (!s_camera_set || b == nullptr || port_draw_all != 0)
    {
        return -1;
    }
    static Sides sides;
    if (!SidesKept(sides, world, s_view_count))
    {
        /* Depth runs 0 (far) to w (near). */
        const float *m = s_view_projection;
        static const float kSign[6][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
        for (int k = 0; k < 6; k++)
        {
            float p[4];
            for (int i = 0; i < 4; i++)
            {
                const float *c = m + i * 4;
                p[i] = kSign[k][0] * c[0] + kSign[k][1] * c[1] + kSign[k][2] * c[2] + (k < 5 ? c[3] : 0.0f);
            }
            AddSide(sides, p);
        }
    }
    const int out = WhollyOut(sides, b);
#ifdef PORT_VERIFY
    PortVerify(0, out == OldUnitCulled(world, b));
#endif
    if (port_report >= 2 && out != 0) port_skipped++;
    return out;
}

/* Can the shadow not reach this box?  Beside the light's picture, or all of it on
 * the lamp's side of the character. */
bool PortShadowMisses(const float *world, const float *b)
{
    if (!s_shadow_live || s_shadow_dark <= 0.0f)
    {
        return true;
    }
    if (b == nullptr)
    {
        return false;
    }
    static Sides sides;
    if (!SidesKept(sides, world, s_shadow_count))
    {
        const float *m = s_shadow_clip;
        for (int k = 0; k < 4; k++)
        {
            const float sign = (k & 1) ? 1.0f : -1.0f;
            float p[4];
            for (int i = 0; i < 4; i++)
            {
                p[i] = sign * m[i * 4 + (k >> 1)] + m[i * 4 + 3];
            }
            AddSide(sides, p);
        }
        AddSide(sides, s_shadow_plane);
    }
    const bool out = WhollyOut(sides, b);
#ifdef PORT_VERIFY
    PortVerify(1, out == OldShadowMisses(world, b));
#endif
    return out;
}
/* The same for a block's eight corners, before any of it is looked at (gra3dShadow.c). */
int VitaBlockUnshadowed(const float *world, const float (*c)[4])
{
    float b[6] = {c[0][0], c[0][1], c[0][2], c[0][0], c[0][1], c[0][2]};
    for (int i = 1; i < 8; i++)
    {
        for (int k = 0; k < 3; k++)
        {
            b[k] = std::min(b[k], c[i][k]);
            b[3 + k] = std::max(b[3 + k], c[i][k]);
        }
    }
    return PortShadowMisses(world, b) || VitaUnitCulled(world, b) > 0;
}

const uint32_t *VitaRendererReadDisplay(void) { return nullptr; }

void VitaRendererTotalsGet(VitaRendererTotals *out) { *out = s_totals; }

/* port/main_3ds.cpp: steps that are thought but not drawn, and the meter */
extern "C" int port_skip_draw;
extern int port_remake_textures;
void PortFrameBegins(void);
void PortMeterTick(bool drawn);
void PortPackFence(void); /* miopan_graph3d.cpp */
extern "C" void PortReportBegin(void); /* map_3ds.cpp */
extern "C" int  PortReportEnd(void);
extern "C" const char *volatile port_where; /* main_3ds.cpp */
extern "C" void PortShadowTrial(void); /* main_3ds.cpp */

extern "C" {

/* ---- frame ------------------------------------------------------------- */

/* Set while a developed photo is on the screen: its page is nearer than anything. */
static bool s_photo_covers;

void MioPan_RendererBeginFrame(void)
{
    s_photo_covers = false;
    EnsureSettings();
    PortFrameBegins();
    if (port_report == 1 && !port_skip_draw)
    {
        port_report = 2;
        PortReportBegin();
    }
    else if (port_report == 0 && !port_skip_draw)
    {
        static int n;
        if (++n % 60 == 0) /* every few seconds, a look at the doors: map_3ds.cpp */
        {
            port_report = 3;
            port_pieces = port_skipped = port_bright = 0;
        }
    }
    if (!port_skip_draw)
    {
        MioPanProfileScope scope(MIOPAN_PROFILE_RENDERER_ACQUIRE);
        GfxBeginFrame();
        if (port_remake_textures && GfxRecording())
        {
            /* The chip has finished all it was given, and nothing of this
             * frame is recorded yet.  Textures the game holds on to stay. */
            port_remake_textures = 0;
            GfxDrain();
            unsigned gone = 0, held = 0;
            for (auto it = s_textures.begin(); it != s_textures.end();)
            {
                if (it->second.pinned)
                {
                    held++;
                    ++it;
                    continue;
                }
                for (auto e = s_tex0.begin(); e != s_tex0.end();)
                {
                    e = e->second.texture == &it->second ? s_tex0.erase(e) : ++e;
                }
                GfxTexDestroy(&it->second.gfx);
                it = s_textures.erase(it);
                gone++;
            }
            VitaLog("textures made again: %u, kept by the game: %u", gone, held);
        }
    }
    /* s_camera_set stays: so does the camera (GfxResumeCamera). */
    GfxResumeFog();
    GfxResumeCamera();
}

extern "C" void PortMapFrame(void);
extern "C" void PortJumpTick(void); /* port/main_3ds.cpp */
#ifdef READ_TEST
static void ReadTest(void)
{
    static int n;
    if (++n % 300 != 0 || n > 4500) return;
    static unsigned char pic[640 * 224 * 4];
    const int ok = MioPan_RendererReadbackScreen(pic, 640, 0, 0, 640, 448, 640, 224);
    if (FILE *f = fopen("sdmc:/fatalframe2/read.raw", "wb")) { fwrite(pic, 1, ok ? sizeof pic : 1, f); fclose(f); }
}
#endif
#ifdef SHOT_TEST
static void ShotTest(void)
{
    if (!GfxDrewSomething()) return;
    Copied c = {};
    c.columns = GfxColumns();
    c.shot = GfxShotLive(ShotsInUse(1));
    static const float uv[12] = {0, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 1};
    GfxSetBlend(0x88);
    GfxVtx *v = c.shot ? GfxTriangles(c.shot, false, false, 6, 0) : nullptr;
    for (int i = 0; v && i < 6; i++) { const float xy[2] = {uv[i * 2] * 200, uv[i * 2 + 1] * 140}; v[i] = ShotVertex(c, xy, uv[i * 2], uv[i * 2 + 1], 128, 128, 128, 128); }
    c.shot = GfxShotLast(0, &c.columns);
    v = c.shot ? GfxTriangles(c.shot, false, false, 6, 0) : nullptr;
    for (int i = 0; v && i < 6; i++) { const float xy[2] = {uv[i * 2] * 200 + 440, uv[i * 2 + 1] * 140}; v[i] = ShotVertex(c, xy, uv[i * 2], uv[i * 2 + 1], 128, 128, 128, 128); }
}
#endif
void MioPan_RendererEndFrame(void)
{
#ifdef SHOT_TEST
    ShotTest();
#endif
#ifdef READ_TEST
    ReadTest();
#endif
    PortJumpTick();
    if (port_report == 2)
    {
        port_report = PortReportEnd();
    }
    if (port_report == 3) port_report = 0;
    if (!port_skip_draw)
    {
        PortMapFrame();
    }
    port_where = "waiting for the drawing core";
    PortPackFence(); /* the next step may change or unload any model */
    {
        MioPanProfileScope scope(MIOPAN_PROFILE_RENDERER_ACQUIRE);
        GfxWaitForChip();
    }
    {
        MioPanProfileScope scope(MIOPAN_PROFILE_RENDERER_SUBMIT);
        GfxEndFrame();
    }
    if (!port_skip_draw)
    {
        VitaPerfFrameEnd(s_frame);
    }
    s_frame = VitaFrameCounts{};
    s_vertex_stream.clear();
    s_index_stream.clear();
    s_stream_open = 0;
    s_frame_index++;
    MioPan_GsResetFrameMetrics();
    PortMeterTick(!port_skip_draw);
    VitaHarnessFrame();
}

unsigned long long MioPan_RendererGetFrameIndex(void) { return s_frame_index; }

void MioPan_RendererProcessEvent(const union SDL_Event *event)
{
    if (event->type == SDL_EVENT_QUIT)
    {
        VitaPerfWrite();
        VitaLog("quit event");
        sceKernelExitProcess(0);
    }
    MioPan_InputProcessEvent(event);
}

int MioPan_RendererHoldInBackground(void) { return 0; }
void MioPan_RendererSetPresentInterval(int) {}

/* ---- textures ---------------------------------------------------------- */

/* A handle the game keeps, so that it can stop sending the texture to the PS2's
 * video memory before every draw.  It is never told when the handle is dropped,
 * so such a texture stays; past the limit the answer is "no". */
const void *MioPan_RendererResolveTexture(const sceGsTex0 *tex0)
{
    if (!s_resident_textures || tex0 == nullptr || IsScreenCopy(tex0))
    {
        return nullptr;
    }
    Texture *t = GetTexture(tex0);
    if (t != nullptr && !t->pinned)
    {
        if (s_pinned_bytes + t->gfx.bytes > (GfxCanSharp() ? 20u * 1024 * 1024 : kMaxPinnedBytes))
        {
            static bool said;
            if (!said)
            {
                said = true;
                VitaLog("gfx: kept textures are full");
            }
            return nullptr;
        }
        s_pinned_bytes += t->gfx.bytes;
        t->pinned = true;
    }
    return t;
}
/* The game's side drops its handles without a word, so now and then it is asked
 * for every one it still has: nothing kept, then each one kept again. */
extern "C" void PortKeepBegin(void)
{
    s_pinned_bytes = 0;
    for (auto &t : s_textures)
    {
        t.second.pinned = false;
    }
}
extern "C" void PortKeep(const void *handle)
{
    Texture *t = (Texture *)handle;
    if (t != nullptr && !t->pinned)
    {
        t->pinned = true;
        s_pinned_bytes += t->gfx.bytes;
    }
}
extern "C" void PortKeepEnd(void)
{
    while (GfxCanSharp() && GfxFreeMemory() < 10u * 1024 * 1024 && EvictOne(90))
    {
        s_dropped++;
    }
    static unsigned n;
    if (n++ % 6 == 0)
    {
        VitaLog("textures: %u, %u KB held, %u dropped, linear %u KB free",
                (unsigned)s_textures.size(), (unsigned)(s_pinned_bytes / 1024), s_dropped,
                (unsigned)(GfxFreeMemory() / 1024));
    }
}
extern "C" int PortMemoryLow(void) { return GfxCanSharp() && GfxFreeMemory() < 11u * 1024 * 1024; }

void MioPan_RendererSetResidentTextures(int enable) { s_resident_textures = enable != 0; }
int  MioPan_RendererGetResidentTextures(void) { return s_resident_textures; }
void MioPan_RendererCountTextureCapture(void) {}
void MioPan_RendererCountSkippedTextureUpload(void) {}
void MioPan_RendererCountTextureReplay(void) {}
void MioPan_RendererSetFontTexture(int bank, const sceGsTex0 *tex0)
{
    s_font_set = bank >= 0 && bank < 4 && tex0 != nullptr;
    if (s_font_set)
    {
        s_font_bank = bank;
        s_font[bank] = *tex0;
    }
}
int  MioPan_RendererHasHdMainFont(void) { return 0; }

/* ---- 2D ---------------------------------------------------------------- */

void MioPan_RendererDrawTexturedQuad(const sceGsTex0 *tex0, const sceGsTex1 *,
                                     const float *xy, const float *uv,
                                     unsigned char r, unsigned char g,
                                     unsigned char b, unsigned char a)
{
    TexturedQuad(tex0, xy, uv, r, g, b, a, 5);
}
void MioPan_RendererDrawTexturedQuadClamp(const sceGsTex0 *tex0,
                                          const sceGsTex1 *, const float *xy,
                                          const float *uv, uint64_t clamp,
                                          unsigned char r, unsigned char g,
                                          unsigned char b, unsigned char a)
{
    TexturedQuad(tex0, xy, uv, r, g, b, a, clamp);
}
/* The sky's clouds and the strip along the horizon.  The clouds fade into the
 * fog's colour with distance, and that colour is what MapSkySetBg() has just
 * laid under them: so they are drawn that much thinner. */
void MioPan_RendererDrawSkyQuad(const sceGsTex0 *tex0, const float *xy, const float *uv,
                                const unsigned char *fog, unsigned char r, unsigned char g,
                                unsigned char b, unsigned char a)
{
    if (!GfxRecording() || tex0 == nullptr || xy == nullptr || uv == nullptr)
    {
        return;
    }
    if (fog != nullptr && fog[0] == 0 && fog[1] == 0 && fog[2] == 0 && fog[3] == 0)
    {
        return;
    }
    Texture *t = GetTexture(tex0);
    if (t == nullptr)
    {
        return;
    }
    static const int order[6] = {0, 1, 2, 2, 1, 3};
    GfxVtx *v = GfxTriangles(&t->gfx, true, true, 6, 0);
    for (int i = 0; v != nullptr && i < 6; i++)
    {
        const int k = order[i];
        v[i] = TexVertex(xy + k * 2, uv[k * 2] * t->gfx.uscale, uv[k * 2 + 1] * t->gfx.vscale, r, g,
                         b, fog != nullptr ? a * fog[k] / 255 : a);
    }
}
void MioPan_RendererDrawFontQuad(const float *xy, const float *uv, unsigned char r,
                                 unsigned char g, unsigned char b, unsigned char a)
{
    if (s_font_set)
    {
        TexturedQuad(&s_font[s_font_bank], xy, uv, r, g, b, a, 5);
    }
}
void MioPan_RendererDrawSolidQuad(const float *xy, const unsigned char *rgba)
{
    if (!GfxRecording() || xy == nullptr || rgba == nullptr)
    {
        return;
    }
    GfxVtx *v = GfxTriangles(nullptr, false, false, 6, 0);
    static const int order[6] = {0, 1, 2, 2, 1, 3};
    for (int i = 0; v != nullptr && i < 6; i++)
    {
        v[i] = FlatVertex(xy + order[i] * 2, rgba + order[i] * 4);
    }
}
void MioPan_RendererDrawSolidTriangles2D(const float *xy, const unsigned char *rgba, int n)
{
    if (!GfxRecording() || xy == nullptr || rgba == nullptr || n < 3 || n % 3 != 0)
    {
        return;
    }
    GfxVtx *v = GfxTriangles(nullptr, false, false, n, 0);
    for (int i = 0; v != nullptr && i < n; i++)
    {
        v[i] = FlatVertex(xy + i * 2, rgba + i * 4);
    }
}
void MioPan_RendererDrawTexturedTriangles2D(const sceGsTex0 *tex0,
                                            const float *xy, const float *uv,
                                            const unsigned char *rgba,
                                            const float *ndc_z, int n, int uv_normalised,
                                            int projected, int depth_test)
{
    if (s_photo_covers && depth_test != 0)
    {
        return;
    }
    if (!GfxRecording() || tex0 == nullptr || xy == nullptr || uv == nullptr ||
        rgba == nullptr || n < 3 || n % 3 != 0)
    {
        return;
    }
    (void)projected; /* the 4:3 picture needs no other place for these */
    const int depth = depth_test != 0 && ndc_z != nullptr ? 1 : 0;
    if (const Copied *c = KeptCopy(tex0))
    {
        const float us = uv_normalised ? (float)(1 << tex0->TW) / c->w : 1.0f / c->w;
        const float vs = uv_normalised ? (float)(1 << tex0->TH) / c->h : 1.0f / c->h;
        GfxVtx     *v = GfxTriangles(c->shot, false, false, n, depth);
        for (int i = 0; v != nullptr && i < n; i++)
        {
            v[i] = ShotVertex(*c, xy + i * 2, uv[i * 2] * us, uv[i * 2 + 1] * vs, rgba[i * 4],
                              rgba[i * 4 + 1], rgba[i * 4 + 2], rgba[i * 4 + 3]);
            if (depth != 0) v[i].z = -ndc_z[i];
        }
        return;
    }
    if (IsScreenCopy(tex0))
    {
        return;
    }
    Texture *t = GetTexture(tex0);
    if (t == nullptr)
    {
        return;
    }
    GfxVtx *v = GfxTriangles(&t->gfx, true, true, n, depth);
    const float us = uv_normalised ? (float)(1 << tex0->TW) : 1.0f;
    const float vs = uv_normalised ? (float)(1 << tex0->TH) : 1.0f;
    for (int i = 0; v != nullptr && i < n; i++)
    {
        v[i] = TexVertex(xy + i * 2, uv[i * 2] * us * t->gfx.uscale,
                         uv[i * 2 + 1] * vs * t->gfx.vscale, rgba[i * 4], rgba[i * 4 + 1],
                         rgba[i * 4 + 2], rgba[i * 4 + 3]);
        if (depth != 0) v[i].z = -ndc_z[i]; /* near -1, far +1 -> the other way round */
    }
}
void MioPan_RendererDrawLine2D(const float *, const unsigned char *, float) {}
void MioPan_RendererSetGs2dDepth(unsigned int) {}
void MioPan_RendererBeginAnchor(const float *) {}
void MioPan_RendererBeginScreenAnchor(float, float, float) {}
void MioPan_RendererEndAnchor(void) {}

/* ---- 3D ---------------------------------------------------------------- */

static float s_z_scale, s_z_offset;
static bool  s_z_known;
void MioPan_RendererSet3DViewProjection(const float *view, const float *projection)
{
    if (view != nullptr && projection != nullptr)
    {
        memmove(s_view_now, view, sizeof(s_view_now));
        memmove(s_projection_now, projection, sizeof(s_projection_now));
        for (int row = 0; row < 4; row++)
        {
            for (int col = 0; col < 4; col++)
            {
                s_view_projection[row * 4 + col] =
                    view[row * 4] * projection[col] + view[row * 4 + 1] * projection[4 + col] +
                    view[row * 4 + 2] * projection[8 + col] +
                    view[row * 4 + 3] * projection[12 + col];
            }
        }
        s_view_count++;
        GfxSetCamera(view, projection);
        s_camera_set = true;
        s_z_known = projection[11] != 0.0f;
        if (s_z_known)
        {
            s_z_scale = projection[10] / projection[11];
            s_z_offset = projection[14] - s_z_scale * projection[15];
        }
    }
}

void MioPan_RendererDrawClipLine(const float *positions, const unsigned char *,
                                 float, int)
{
    Draw3D(nullptr, positions, 4, 2);
}
void MioPan_RendererDrawClipPoint(const float *position, const unsigned char *,
                                  float, int)
{
    Draw3D(nullptr, position, 4, 1);
}
/* Depth from the distance, by the same row the 3D shapes use: near 1, far 0. */
extern "C" void PortPhotoCovered(void) { s_photo_covers = true; }

/* For the flat shader, whose depth runs the other way over twice the range. */
static inline float FlatDepth(float w, float ndc_z)
{
    return w > 0.0f && s_z_known ? 2.0f * (s_z_scale + s_z_offset / w) - 1.0f : -ndc_z;
}
static bool GlowBlend(void)
{
    const unsigned c = (unsigned)s_alpha_now & 0xcf;
    return c == 0x48 || c == 0x42; /* added to, or taken from, what is there */
}

extern "C" float PortGlowScale(void); /* port/main_3ds.cpp */
static inline float GlowScale(void) { return GlowBlend() ? PortGlowScale() : 1.0f; }

/* World-space effect shapes, already in clip space: worked out on screen here. */
static void ClipTriangles(const sceGsTex0 *tex0, const float *p, const float *uv,
                          const float *rgba, int n, int depth_test, float bias)
{
    if (!GfxRecording() || (s_photo_covers && depth_test != 0) || p == nullptr || n < 3 || n % 3 != 0 || (tex0 != nullptr && IsScreenCopy(tex0)))
    {
        return;
    }
    Texture *t = tex0 != nullptr ? GetTexture(tex0) : nullptr;
    if (tex0 != nullptr && t == nullptr)
    {
        return;
    }
    if (bias != 0.0f && bias > -4.0f / 65535.0f && bias < 4.0f / 65535.0f)
    {
        bias = bias > 0.0f ? 4.0f / 65535.0f : -4.0f / 65535.0f;
    }
    const float tw = t != nullptr ? (float)(1 << tex0->TW) * t->gfx.uscale : 0.0f;
    const float th = t != nullptr ? (float)(1 << tex0->TH) * t->gfx.vscale : 0.0f;
    const int   depth = depth_test == 0 ? 0 : GlowBlend() ? 1 : 2;
    const float glow = GlowScale();
    for (int i = 0; i < n; i += 3)
    {
        const float *q = p + i * 4;
        /* One corner behind the eye: too near to matter. */
        if (!(q[3] > 0.01f && q[7] > 0.01f && q[11] > 0.01f))
        {
            continue;
        }
        GfxVtx *v = GfxTriangles(t != nullptr ? &t->gfx : nullptr, true, true, 3, depth);
        if (v == nullptr)
        {
            return;
        }
        for (int k = 0; k < 3; k++, q += 4)
        {
            const float w = 1.0f / q[3];
            const float xy[2] = {(q[0] * w * 0.5f + 0.5f) * 640.0f, (0.5f - 0.5f * q[1] * w) * 448.0f};
            int c[4] = {128, 128, 128, 128};
            for (int m = 0; rgba != nullptr && m < 4; m++)
            {
                const float x = rgba[(i + k) * 4 + m];
                c[m] = (int)((x > 1.0f ? 1.0f : x > 0.0f ? x : 0.0f) * 128.0f * (m < 3 ? glow : 1.0f) + 0.5f);
            }
            if (t != nullptr)
            {
                v[k] = TexVertex(xy, uv != nullptr ? uv[(i + k) * 2] * tw : 0.0f,
                                 uv != nullptr ? uv[(i + k) * 2 + 1] * th : 0.0f, c[0], c[1], c[2], c[3]);
            }
            else
            {
                const unsigned char flat[4] = {Byte(c[0] * 255 / 128), Byte(c[1] * 255 / 128),
                                               Byte(c[2] * 255 / 128), (unsigned char)c[3]};
                v[k] = FlatVertex(xy, flat);
            }
            v[k].z = FlatDepth(q[3], q[2] * w) - bias;
        }
    }
}

void MioPan_RendererDrawClipTriangles(const sceGsTex0 *tex0, const float *positions, const float *uv,
                                      const float *rgba, int n, int depth_test)
{
    ClipTriangles(tex0, positions, uv, rgba, n, depth_test, 0.0f);
}
void MioPan_RendererDrawBillboardTriangles(const sceGsTex0 *tex0, const float *positions,
                                           const float *uv, const float *rgba, int n, int depth_test,
                                           float ndc_z_bias)
{
    ClipTriangles(tex0, positions, uv, rgba, n, depth_test, ndc_z_bias);
}

/* One flat piece at a point in the world: xy is top left, top right, bottom left,
 * bottom right; uv in texels. */
void MioPan_RendererDrawTexturedQuadDepth(const sceGsTex0 *tex0, const sceGsTex1 *, const float *xy,
                                          const float *uv, float ndc_z, float view_depth,
                                          unsigned char r, unsigned char g, unsigned char b,
                                          unsigned char a)
{
    if (!GfxRecording() || s_photo_covers || tex0 == nullptr || xy == nullptr || uv == nullptr)
    {
        return;
    }
    const Copied *copy = KeptCopy(tex0);
    if (copy == nullptr && IsScreenCopy(tex0))
    {
        return;
    }
    Texture *t = copy == nullptr ? GetTexture(tex0) : nullptr;
    GfxVtx  *v = copy != nullptr || t != nullptr
                     ? GfxTriangles(t != nullptr ? &t->gfx : copy->shot, false, false, 6, 1)
                     : nullptr;
    static const int order[6] = {0, 1, 2, 2, 1, 3};
    for (int i = 0; v != nullptr && i < 6; i++)
    {
        const int k = order[i];
        v[i] = t != nullptr ? TexVertex(xy + k * 2, uv[k * 2] * t->gfx.uscale,
                                        uv[k * 2 + 1] * t->gfx.vscale, r, g, b, a)
                            : ShotVertex(*copy, xy + k * 2, uv[k * 2] / copy->w,
                                         uv[k * 2 + 1] / copy->h, r, g, b, a);
        v[i].z = FlatDepth(view_depth, ndc_z);
    }
}

/* Candles: a run of billboards with one picture. */
extern "C++" void VitaDrawFlames(const sceGsTex0 *tex0, const VitaFlame *f, int count, const float uv[8])
{
    static const int corner[6] = {0, 1, 2, 1, 3, 2};
    for (int i = 0; i < count && GfxRecording(); i++)
    {
        float p[24], st[12], c[24];
        for (int k = 0; k < 6; k++)
        {
            memcpy(p + k * 4, f[i].clip[corner[k]], 16);
            memcpy(st + k * 2, uv + corner[k] * 2, 8);
            for (int m = 0; m < 4; m++)
            {
                c[k * 4 + m] = f[i].rgba[m] / 128.0f;
            }
        }
        ClipTriangles(tex0, p, st, c, 6, 1, 0.0f);
    }
}

/* A torch's flame: up to 200 soft squares.  Seen from close by they cover the
 * picture many times over, so there is a limit on how much of it they may paint. */
extern "C++" void VitaDrawParticles(const sceGsTex0 *tex0, const VitaParticle *p, int count)
{
    if (!GfxRecording() || count <= 0)
    {
        return;
    }
    static uint32_t frame;
    static float    area;
    if (frame != GfxFrame())
    {
        frame = GfxFrame();
        area = 0.0f;
    }
    if (s_photo_covers)
    {
        return;
    }
    const Copied *copy = KeptCopy(tex0);
    if (copy == nullptr && IsScreenCopy(tex0))
    {
        return;
    }
    Texture *t = copy == nullptr ? GetTexture(tex0) : nullptr;
    if (copy == nullptr && t == nullptr)
    {
        return;
    }
    const float tw = (float)(1 << tex0->TW), th = (float)(1 << tex0->TH);
    static const int corner[6] = {0, 1, 2, 2, 1, 3};
    const float glow = GlowScale();
    for (int i = 0; i < count; i++)
    {
        VitaParticle a = p[i];
        for (int k = 0; k < 3; k++)
        {
            a.rgba[k] = (unsigned char)(a.rgba[k] * glow + 0.5f);
        }
        area += a.half * a.half * 4.0f;
        if (area > 640.0f * 448.0f * 3.0f)
        {
            return;
        }
        GfxVtx *v = GfxTriangles(t != nullptr ? &t->gfx : copy->shot, false, false, 6, 1);
        if (v == nullptr)
        {
            return;
        }
        s_particles_drawn++;
        const float z = FlatDepth(a.view_depth, a.ndc_z);
        for (int k = 0; k < 6; k++)
        {
            const bool  right = corner[k] & 1, low = corner[k] & 2;
            const float xy[2] = {a.x - 1728.0f + (right ? a.half : -a.half),
                                 a.y - 1824.0f + (low ? a.half : -a.half)};
            const float u = (right ? 0.99f : 0.01f) * tw, w = (low ? 0.99f : 0.01f) * th;
            v[k] = t != nullptr ? TexVertex(xy, u * t->gfx.uscale, w * t->gfx.vscale, a.rgba[0],
                                            a.rgba[1], a.rgba[2], a.rgba[3])
                                : ShotVertex(*copy, xy, u / copy->w, w / copy->h, a.rgba[0], a.rgba[1],
                                             a.rgba[2], a.rgba[3]);
            v[k].z = z;
        }
    }
}

unsigned int MioPan_RendererBeginMeshStream(const sceGsTex0 *tex0,
                                            int expected_vertex_count,
                                            const float *local_world,
                                            const MioPanLightState *lights,
                                            const void *texture)
{
    if ((expected_vertex_count % 3) != 0)
    {
        return 0;
    }
    return OpenStream(tex0, local_world, false, texture, lights);
}
unsigned int MioPan_RendererBeginIndexedMeshStream(const sceGsTex0 *tex0, int max_vertices,
                                                   int max_indices,
                                                   const float *local_world,
                                                   const MioPanLightState *lights,
                                                   const void *texture)
{
    if (!s_indexed_streams || (max_indices % 3) != 0 || max_vertices > 65535)
    {
        return 0;
    }
    return OpenStream(tex0, local_world, true, texture, lights);
}
void MioPan_RendererAppendMeshTriangle(unsigned int stream,
                                       const MioPanMeshVertexInput vertices[3])
{
    if (stream == 0 || stream != s_stream_open)
    {
        return;
    }
    PushVertices(vertices, 3);
}
void MioPan_RendererAppendIndexedMesh(unsigned int stream,
                                      const MioPanMeshVertexInput *vertices,
                                      int vertex_count,
                                      const unsigned int *indices,
                                      int index_count)
{
    if (stream == 0 || stream != s_stream_open || vertices == nullptr || indices == nullptr)
    {
        return;
    }
    const uint32_t base = (uint32_t)s_mesh.vertices.size();
    PushVertices(vertices, vertex_count);
    const size_t first = s_mesh.indices.size();
    s_mesh.indices.resize(first + index_count);
    uint32_t *out = s_mesh.indices.data() + first;
    for (int i = 0; i < index_count; i++)
    {
        out[i] = base + indices[i];
    }
}
void MioPan_RendererCommitMeshStream(unsigned int stream)
{
    if (stream != 0 && stream == s_stream_open)
    {
        s_stream_open = 0;
        DrawStream();
    }
}
void MioPan_RendererAbortMeshStream(unsigned int stream)
{
    if (stream == s_stream_open)
    {
        s_stream_open = 0;
    }
}

unsigned int MioPan_RendererCreateResidentMesh(const MioPanResidentVertex *vertices,
                                               unsigned int vertex_count,
                                               const unsigned int *indices,
                                               unsigned int index_count)
{
    if (vertices == nullptr || indices == nullptr || vertex_count == 0 || vertex_count > 65535 ||
        index_count == 0 || (index_count % 3u) != 0)
    {
        return 0;
    }
    std::vector<GfxStaticVtx> v(vertex_count);
    for (unsigned i = 0; i < vertex_count; i++)
    {
        const MioPanResidentVertex &in = vertices[i];
        v[i] = {in.position[0], in.position[1], in.position[2], in.uv[0], 1.0f - in.uv[1]};
    }
    std::vector<int8_t> normals(vertex_count * 4);
    for (unsigned i = 0; i < vertex_count; i++)
    {
        PackNormal(&normals[i * 4], vertices[i].normal);
    }
    std::vector<uint16_t> idx(index_count);
    for (unsigned i = 0; i < index_count; i++)
    {
        idx[i] = (uint16_t)(indices[i] < vertex_count ? indices[i] : 0);
    }
    unsigned id, dropped = 0;
    while ((id = GfxStaticCreate(v.data(), (int)vertex_count, idx.data(), (int)index_count,
                                 normals.data())) == 0 &&
           EvictOne())
    {
        dropped++;
    }
    if (dropped != 0)
    {
        static int said_drop;
        if (said_drop++ < 8)
        {
            VitaLog("gfx: dropped %u textures to fit a shape of %u vertices", dropped, vertex_count);
        }
    }
    if (id == 0)
    {
        static int said;
        if (said++ < 4)
        {
            VitaLog("gfx: no memory for a mesh of %u vertices", vertex_count);
        }
        return 0;
    }
    const uint32_t bytes = vertex_count * (sizeof(GfxStaticVtx) + 4) + index_count * 2;
    s_resident[id] = Resident{vertex_count, index_count, bytes};
    s_totals.resident_meshes++;
    s_totals.resident_bytes += bytes;
    if (s_totals.resident_bytes > s_totals.resident_bytes_peak)
    {
        s_totals.resident_bytes_peak = s_totals.resident_bytes;
    }
    return id;
}
void MioPan_RendererReleaseResidentMesh(unsigned int mesh)
{
    const auto found = s_resident.find(mesh);
    if (found != s_resident.end())
    {
        GfxStaticRelease(mesh);
        s_totals.resident_meshes--;
        s_totals.resident_bytes -= found->second.bytes;
        s_resident.erase(found);
    }
}
/* rgba: four floats a vertex, turned into bytes by the drawing core; or rgba8:
 * the bytes themselves, copied here. */
static int DrawResident(unsigned int mesh, unsigned int first_vertex,
                        unsigned int vertex_count, unsigned int first_index,
                        unsigned int index_count, const float *rgba,
                        const unsigned int *rgba8, const sceGsTex0 *tex0,
                        const float *local_world, const MioPanLightState *lights,
                        const void *texture)
{
    if (!s_resident_meshes || (rgba == nullptr && rgba8 == nullptr) || vertex_count == 0 ||
        index_count == 0 || s_resident.find(mesh) == s_resident.end())
    {
        return 0;
    }
    if (!MeshWanted() || Casting())
    {
        return 1;
    }
    MioPanProfileScope scope(MIOPAN_PROFILE_RENDERER_RECORD);
    float us, vs; /* room textures are powers of two: st map straight across */
    GfxTex *tex = MeshTexture(tex0, texture, &us, &vs);
    int      origin;
    uint8_t *colours = GfxRoomColours(mesh, (int)first_vertex, (int)vertex_count, &origin);
    if (colours == nullptr)
    {
        return 1;
    }
    /* Turning the colours and lights into the chip's form is the drawing
     * core's work; only a plain copy of them is made here. */
    const size_t head = offsetof(RoomJob, rgba);
    const size_t floats = rgba8 != nullptr ? 0 : vertex_count * 4 * sizeof(float);
    if (port_report >= 2)
    {
        port_pieces++;
        for (unsigned i = 0; i < vertex_count * 3; i++)
        {
            const float c = rgba8 != nullptr ? (float)((const uint8_t *)rgba8)[i / 3 * 4 + i % 3]
                                             : rgba[i / 3 * 4 + i % 3] * 255.0f;
            port_bright = std::max(port_bright, (int)c);
        }
    }
    if (rgba8 != nullptr)
    {
        memcpy(colours, rgba8, vertex_count * 4);
    }
    RoomJob *job = (RoomJob *)GfxJob(DrawRoom, (uint32_t)(head + floats));
    if (job == nullptr)
    {
        return 1;
    }
    job->tex = tex;
    job->colours = colours;
    job->mesh = mesh;
    job->origin = origin;
    job->first_vertex = (int)first_vertex;
    job->vertex_count = (int)vertex_count;
    job->first_index = (int)first_index;
    job->index_count = (int)index_count;
    job->lit = lights != nullptr;
    job->has_world = local_world != nullptr;
    if (local_world != nullptr)
    {
        memcpy(job->world, local_world, sizeof(job->world));
    }
    if (lights != nullptr)
    {
        static unsigned count;
        static float    fill;
        const float     now = PortFillLight();
        job->lamps = count != port_lights_count || fill != now;
        if (job->lamps)
        {
            memcpy(&job->lights, lights, sizeof(job->lights));
            count = port_lights_count;
            fill = now;
        }
    }
    job->ready = rgba8 != nullptr;
    if (floats != 0)
    {
        memcpy(job->rgba, rgba, floats);
    }
    GfxMark3D(tex);
    GfxJobSend();
    s_frame.draws3d++;
    s_frame.resident_draws++;
    s_frame.vertices3d += vertex_count;
    s_frame.resident_vertices += vertex_count;
    return 1;
}
int MioPan_RendererDrawResidentMesh(unsigned int mesh, unsigned int first_vertex,
                                    unsigned int vertex_count, unsigned int first_index,
                                    unsigned int index_count,
                                    const float *rgba, const sceGsTex0 *tex0,
                                    const float *local_world, const MioPanLightState *lights,
                                    const void *texture)
{
    return DrawResident(mesh, first_vertex, vertex_count, first_index, index_count, rgba,
                        nullptr, tex0, local_world, lights, texture);
}
int MioPan_RendererDrawResidentMeshBytes(unsigned int mesh, unsigned int first_vertex,
                                         unsigned int vertex_count, unsigned int first_index,
                                         unsigned int index_count,
                                         const unsigned int *rgba8, const sceGsTex0 *tex0,
                                         const float *local_world,
                                         const MioPanLightState *lights,
                                         const void *texture)
{
    return DrawResident(mesh, first_vertex, vertex_count, first_index, index_count, nullptr,
                        rgba8, tex0, local_world, lights, texture);
}
void MioPan_RendererSetResidentMeshes(int enable) { s_resident_meshes = enable != 0; }
int  MioPan_RendererGetResidentMeshes(void) { return s_resident_meshes; }
void MioPan_RendererSetIndexedStreams(int enable) { s_indexed_streams = enable != 0; }
int  MioPan_RendererGetIndexedStreams(void) { return s_indexed_streams; }

/* ---- effects, captures, readbacks -------------------------------------- */

/* The screen as drawn so far, or a copy the game made before, under another
 * address.  Asked before anything is drawn, or in a step that is not drawn, what
 * the PS2 had there was the picture on the screen. */
void MioPan_RendererCaptureGsBlock(unsigned int dst, unsigned int src, int w, int h)
{
    s_frame.captures++;
    if (src != MIOPAN_GS_CAPTURE_LIVE)
    {
        const Copied *from = FindCopied(src);
        if (from != nullptr)
        {
            const Copied c = *from;
            NoteCopied(dst, w, c.shot, h, c.columns);
        }
        return;
    }
    int columns = GfxColumns();
    const Copied *c = FindCopied(dst);
    const bool    same = c != nullptr && (int)c->width == w / 64 && c->h == h;
    if (dst == kTrail)
    {
        /* Copied where the PS2 does it, before the scene is brightened: from the
         * finished picture the brightness would grow with every step.  Only while
         * something uses it, and from the last drawn step when this one is not. */
        if (GfxRecording() && GfxDrewSomething() && s_trail_wanted > 0)
        {
            s_trail_wanted--;
            NoteCopied(dst, w, GfxShotLive(ShotsInUse(dst)), h, columns);
        }
        else if (!same || s_trail_wanted == 0)
        {
            NoteCopied(dst, w, nullptr, h, columns);
        }
        return;
    }
    if (!GfxRecording() && !same)
    {
        NoteCopied(dst, w, nullptr, h, columns);
        FindCopied(dst)->owed = true;
        return;
    }
    if (!GfxRecording())
    {
        return; /* a step only thought: the copy from the last drawn one stands */
    }
    GfxTex *shot = GfxDrewSomething() ? GfxShotLive(ShotsInUse(dst)) : GfxShotLast(0, &columns);
    NoteCopied(dst, w, shot, h, columns);
}
static Copied s_still; /* the picture behind the menus and the pause screen */
void MioPan_RendererCaptureScreen(unsigned int addr)
{
    s_frame.captures++;
    NoteCopied(addr, 640);
    int columns = 800;
    s_still = Copied();
    s_still.addr = addr;
    s_still.shot = GfxShotLast(1, &columns);
    s_still.columns = columns;
}
/* Straight from the newest finished picture, averaged down to the size asked. */
int MioPan_RendererReadbackScreen(unsigned char *dst, int pitch, int src_x, int src_y, int src_w,
                                  int src_h, int dst_w, int dst_h)
{
    if (dst == nullptr || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0)
    {
        return 0;
    }
    if (!GfxRecording())
    {
        GfxDrain();
    }
    int                  columns = 400;
    const unsigned char *pic = PresentLast(&columns);
    if (pic == nullptr)
    {
        return 0;
    }
    pitch = pitch > 0 ? pitch : dst_w;
    /* 640x448 -> columns and dots of the picture, in 1/256ths */
    const int across = columns * 256 / 800, down = 240 * 256 / 448, left = columns / 10;
    for (int y = 0; y < dst_h; y++)
    {
        int y0 = (int)((long long)(src_y * dst_h + src_h * y) * down / dst_h) >> 8;
        int y1 = (int)((long long)(src_y * dst_h + src_h * (y + 1)) * down / dst_h) >> 8;
        y0 = y0 < 0 ? 0 : y0 > 239 ? 239 : y0;
        y1 = y1 <= y0 ? y0 + 1 : y1 > 240 ? 240 : y1;
        unsigned char *out = dst + (size_t)y * pitch * 4;
        for (int x = 0; x < dst_w; x++, out += 4)
        {
            int x0 = left + ((int)((long long)(src_x * dst_w + src_w * x) * across / dst_w) >> 8);
            int x1 = left + ((int)((long long)(src_x * dst_w + src_w * (x + 1)) * across / dst_w) >> 8);
            x0 = x0 < 0 ? 0 : x0 > columns - 1 ? columns - 1 : x0;
            x1 = x1 <= x0 ? x0 + 1 : x1 > columns ? columns : x1;
            unsigned r = 0, g = 0, b = 0, n = 0;
            for (int cx = x0; cx < x1; cx++)
            {
                const unsigned char *p = pic + (cx * 240 + 239 - y0) * 3;
                for (int cy = y0; cy < y1; cy++, p -= 3)
                {
                    b += p[0];
                    g += p[1];
                    r += p[2];
                    n++;
                }
            }
            out[0] = (unsigned char)(r / n);
            out[1] = (unsigned char)(g / n);
            out[2] = (unsigned char)(b / n);
            out[3] = 0x80;
        }
    }
    VitaLog("screen read back: %d,%d %dx%d to %dx%d", src_x, src_y, src_w, src_h, dst_w, dst_h);
    return 1;
}
void MioPan_RendererDrawCapturedScreen(unsigned int addr, unsigned char r, unsigned char g,
                                       unsigned char b, unsigned char a)
{
    s_frame.draws2d++;
    if (!GfxRecording() || s_still.shot == nullptr || s_still.addr != addr)
    {
        return;
    }
    static const float xy[12] = {0, 0, 640, 0, 0, 448, 0, 448, 640, 0, 640, 448};
    GfxSetBlend(0x88); /* source times its opacity, and nothing of the screen */
    GfxVtx *v = GfxTriangles(s_still.shot, false, false, 6, 0);
    for (int i = 0; v != nullptr && i < 6; i++)
    {
        v[i] = ShotVertex(s_still, xy + i * 2, xy[i * 2] / 640.0f, xy[i * 2 + 1] / 448.0f, r, g, b, a);
    }
    GfxSetBlend(0x44);
}
int MioPan_RendererQueryPointOccluded(int slot, const float *point)
{
    const int hidden = point != nullptr ? GfxPointHidden(slot, point) : -1;
    return hidden < 0 ? MIOPAN_DEPTH_PROBE_UNAVAILABLE : hidden;
}
void MioPan_RendererDrawFinderMask(int) {}
void MioPan_RendererSetFinderMask(int enable, float blur, float darken,
                                  float tint, float scale)
{
    s_finder_enable = enable;
    s_finder[0] = blur;
    s_finder[1] = darken;
    s_finder[2] = tint;
    s_finder[3] = scale;
}
void MioPan_RendererGetFinderMask(int *enable, float *blur, float *darken,
                                  float *tint, float *scale)
{
    if (enable) *enable = s_finder_enable;
    if (blur) *blur = s_finder[0];
    if (darken) *darken = s_finder[1];
    if (tint) *tint = s_finder[2];
    if (scale) *scale = s_finder[3];
}
int  MioPan_RendererFilmGrainBegin(int, int) { return 0; }
void MioPan_RendererFilmGrainEnd(void) {}
void MioPan_RendererSetFog(int enable, float f_min, float f_max, float fa, float fb, int r, int g,
                           int b)
{
    const float fog[4] = {f_min, f_max, fa, fb};
    const bool on = enable && f_min - f_min == 0.0f && f_max - f_max == 0.0f && fa - fa == 0.0f &&
                    fb - fb == 0.0f;
    GfxSetFog(on, fog, (uint32_t)((r & 0xff) | (g & 0xff) << 8 | (b & 0xff) << 16));
}
void MioPan_RendererSetGsTestRegister(unsigned long long test)
{
    GfxSetAlphaTest(test);
    GfxSetDepth(test);
}
void MioPan_RendererSetGsAlphaRegister(unsigned long long alpha) { s_alpha_now = alpha; GfxSetBlend(alpha); }
void MioPan_RendererSetGsZbufRegister(unsigned long long zbuf)
{
    GfxSetDepthWrite(((zbuf >> 32) & 1) == 0);
}
void MioPan_RendererSetGsScissorRegister(unsigned long long scissor) { GfxSetScissor(scissor); }
void MioPan_RendererSetSkyCamera(const float *, const float *, float, float,
                                 const float *, float, float) {}
void MioPan_RendererBeginSkyLayer(int, float, float) {}
void MioPan_RendererEndSkyLayer(void) {}
void MioPan_RendererRtBeginPlayer(void) {}
void MioPan_RendererRtEndPlayer(void) {}
void MioPan_RendererNoteLightSource(int, const float *, const float *,
                                    const float *, const float *) {}
void MioPan_RendererNoteBakedLight(int, const float *, const float *,
                                   const float *) {}
unsigned int MioPan_RendererLightSourceEpoch(void) { return 0; }
void MioPan_RendererSetFlashlightSource(const float *, const float *,
                                        const float *, const float *) {}

/* ---- shadows ------------------------------------------------------------ */

/* Is this a body and a light a shadow can be made from?  gra3dMisc.c asks before any of it is used. */
int PortShadowSane(const float (*box)[4], const float *pos, const float *dir, const float *colour, int kind_ok)
{
    bool  good = kind_ok != 0;
    float low[3], high[3], size = 0.0f;
    for (int k = 0; k < 3; k++)
    {
        good = good && !NotFinite(&pos[k]) && !NotFinite(&dir[k]) && !NotFinite(&colour[k]);
        low[k] = high[k] = box[0][k];
        for (int i = 0; i < 8; i++)
        {
            good = good && !NotFinite(&box[i][k]);
            low[k] = std::min(low[k], box[i][k]);
            high[k] = std::max(high[k], box[i][k]);
        }
        size = std::max(size, high[k] - low[k]);
    }
    good = good && size > 1.0f && size < 4000.0f;
    if (good && s_camera_set) /* too small on the screen for its shadow to be made out? */
    {
        const float *m = s_view_projection;
        float top = 1e30f, bottom = -1e30f;
        bool ahead = true;
        for (int i = 0; i < 8; i++)
        {
            const float w = box[i][0] * m[3] + box[i][1] * m[7] + box[i][2] * m[11] + m[15];
            const float y = box[i][0] * m[1] + box[i][1] * m[5] + box[i][2] * m[9] + m[13];
            ahead = ahead && w > 1.0f;
            top = std::min(top, y / w);
            bottom = std::max(bottom, y / w);
        }
        if (ahead && bottom - top < 0.09f) return 0; /* of 2: eleven lines of 240 */
    }
    static int said;
    if (!good && said < 10)
    {
        said++;
        VitaLog("shadow left out: box %.0f %.0f %.0f to %.0f %.0f %.0f, light kind %s", (double)low[0], (double)low[1],
                (double)low[2], (double)high[0], (double)high[1], (double)high[2], kind_ok ? "fine" : "not usable");
    }
    return good;
}
/* Is there any use in building them for this step? (MhCtlDrawShadow) */
int  PortShadowsWanted(void) { return s_shadows_on && !port_skip_draw && GfxRecording(); }
void PortShadowsSet(int on) { s_shadows_on = on != 0; }
void PortShadowsDone(void)
{
    s_shadow_live = false;
    GfxShadowsDone();
    PortShadowTrial();
}
void MioPan_RendererShadowSaveCamera(void)
{
    s_shadow_camera_kept = s_camera_set;
    memcpy(s_shadow_view, s_view_now, sizeof(s_shadow_view));
    memcpy(s_shadow_projection, s_projection_now, sizeof(s_shadow_projection));
}
void MioPan_RendererShadowRestoreCamera(void)
{
    if (s_shadow_camera_kept)
    {
        MioPan_RendererSet3DViewProjection(s_shadow_view, s_shadow_projection);
    }
}
void MioPan_RendererShadowBeginCaster(void)
{
    if (s_caster_depth++ != 0)
    {
        return;
    }
    s_shadow_live = s_shadows_on && s_camera_set && GfxRecording();
    s_shadow_dark = 0.0f;
    if (s_shadow_live)
    {
        GfxShadowBegin();
    }
}
void MioPan_RendererShadowEndCaster(void)
{
    if (s_caster_depth > 0)
    {
        s_caster_depth--;
    }
    if (s_caster_depth == 0 && s_shadow_live)
    {
        memcpy(s_shadow_clip, s_view_projection, sizeof(s_shadow_clip)); /* the light's, still */
        s_shadow_count++;
        GfxShadowEnd();
    }
}
void MioPan_RendererShadowBeginReceiver(void) { s_receiver_depth++; }
void MioPan_RendererShadowEndReceiver(void)
{
    if (s_receiver_depth > 0)
    {
        s_receiver_depth--;
    }
}
int MioPan_RendererShadowReceiverActive(void)
{
    return s_receiver_depth > 0 && s_caster_depth <= 0;
}
void MioPan_RendererShadowSetStrength(float dark)
{
    s_shadow_dark = NotFinite(&dark) || dark < 0.0f ? 0.0f : dark > 1.0f ? 1.0f : dark;
}
/* The last of the game's calls before the receivers. */
void MioPan_RendererShadowSetProjector(const float *plane, const float *to_light, const float *)
{
    memcpy(s_shadow_plane, plane, sizeof(s_shadow_plane));
    s_shadow_count++;
    for (int i = 0; i < 4; i++)
    {
        if (NotFinite(&plane[i]) || (i < 3 && NotFinite(&to_light[i])))
        {
            s_shadow_dark = 0.0f;
        }
    }
    if (s_shadow_live)
    {
        GfxShadowLight(s_shadow_dark, plane, to_light);
    }
    static int said;
    if (s_shadow_live && said < 6)
    {
        said++;
        VitaLog("shadow: %.2f dark, light from %.2f %.2f %.2f", (double)s_shadow_dark, (double)to_light[0],
                (double)to_light[1], (double)to_light[2]);
    }
}
void MioPan_RendererShadowReset(void)
{
    s_caster_depth = s_receiver_depth = 0;
    s_shadow_live = false;
}
/* A piece of a room the shadow may lie on; it was drawn in this picture before. */
void PortShadowReceive(unsigned mesh, const float *bounds, const float *world, int first_vertex,
                       int vertex_count, int first_index, int index_count)
{
    if (!s_shadow_live || s_caster_depth > 0 || s_shadow_dark <= 0.0f || PortShadowMisses(world, bounds))
    {
        return;
    }
    GfxShadowDraw(world, mesh, first_vertex, vertex_count, first_index, index_count);
}

/* ---- settings ---------------------------------------------------------- */

void MioPan_RendererGetViewExtend(float *x, float *y)
{
    if (x) *x = 1.0f;
    if (y) *y = 1.0f;
}
void MioPan_RendererGetViewBounds(float *x0, float *y0, float *x1, float *y1)
{
    if (x0) *x0 = 0.0f;
    if (y0) *y0 = 0.0f;
    if (x1) *x1 = kLogicalWidth;
    if (y1) *y1 = kLogicalHeight;
}
void MioPan_RendererSetRenderResolution(int mode, float scale) { s_render_mode = mode; s_render_scale = scale; }
void MioPan_RendererGetRenderResolution(int *mode, float *scale)
{
    if (mode) *mode = s_render_mode;
    if (scale) *scale = s_render_scale;
}
void MioPan_RendererSetUpscaleFilter(int v) { s_upscale = v; }
int  MioPan_RendererGetUpscaleFilter(void) { return s_upscale; }
void MioPan_RendererSetSmooth2d(int v) { s_smooth2d = v; }
int  MioPan_RendererGetSmooth2d(void) { return s_smooth2d; }
void MioPan_RendererSetMsaaSamples(int v) { s_msaa = v; }
int  MioPan_RendererGetMsaaSamples(void) { return s_msaa; }
void MioPan_RendererSetAnisotropy(int v) { s_aniso = v; }
int  MioPan_RendererGetAnisotropy(void) { return s_aniso; }
void MioPan_RendererSetWindowMode(int v) { s_window_mode = v; }
int  MioPan_RendererGetWindowMode(void) { return s_window_mode; }
void MioPan_RendererGetWindowedSize(int *w, int *h)
{
    if (w) *w = 960;
    if (h) *h = 544;
}
void MioPan_RendererSetVsync(int v) { s_vsync = v; }
int  MioPan_RendererGetVsync(void) { return s_vsync; }
void MioPan_RendererSetGpuBackend(int v) { s_gpu_backend = v; }
int  MioPan_RendererGetGpuBackend(void) { return s_gpu_backend; }
void MioPan_RendererSetMuteInBackground(int v) { s_mute_bg = v; }
int  MioPan_RendererGetMuteInBackground(void) { return s_mute_bg; }
void MioPan_RendererSetPauseInBackground(int v) { s_pause_bg = v; }
int  MioPan_RendererGetPauseInBackground(void) { return s_pause_bg; }
void MioPan_RendererSetAspectMode(int mode, float ratio) { s_aspect_mode = mode; s_aspect_ratio = ratio; }
void MioPan_RendererGetAspectMode(int *mode, float *ratio)
{
    if (mode) *mode = s_aspect_mode;
    if (ratio) *ratio = s_aspect_ratio;
}
void  MioPan_RendererSetHdrMode(int v) { s_hdr_mode = v; }
int   MioPan_RendererGetHdrMode(void) { return s_hdr_mode; }
void  MioPan_RendererSetHdrPaperWhite(float v) { s_paper_white = v; }
float MioPan_RendererGetHdrPaperWhite(void) { return s_paper_white; }
void  MioPan_RendererSetHdrPeak(float v) { s_peak = v; }
float MioPan_RendererGetHdrPeak(void) { return s_peak; }
void  MioPan_RendererSetHdrExpansion(float s, float k) { s_hdr_strength = s; s_hdr_knee = k; }
void  MioPan_RendererGetHdrExpansion(float *s, float *k)
{
    if (s) *s = s_hdr_strength;
    if (k) *k = s_hdr_knee;
}
void MioPan_RendererSetGrade(float b, float c, float g, float s)
{
    s_grade[0] = b;
    s_grade[1] = c;
    s_grade[2] = g;
    s_grade[3] = s;
}
void MioPan_RendererGetGrade(float *b, float *c, float *g, float *s)
{
    if (b) *b = s_grade[0];
    if (c) *c = s_grade[1];
    if (g) *g = s_grade[2];
    if (s) *s = s_grade[3];
}
void  MioPan_RendererSetFilmGrain(int v) { s_film_grain = v; }
int   MioPan_RendererGetFilmGrain(void) { return s_film_grain; }
void  MioPan_RendererSetAlphaSharpen(float v) { s_alpha_sharpen = v; }
float MioPan_RendererGetAlphaSharpen(void) { return s_alpha_sharpen; }
void  MioPan_RendererSetAlphaCutoff(float v) { s_alpha_cutoff = v; }
float MioPan_RendererGetAlphaCutoff(void) { return s_alpha_cutoff; }
void MioPan_RendererSetLightingMode(int v) { s_lighting_mode = v; }
/* All lighting on the graphics chip: the game then only hands over colours. */
int  MioPan_RendererGetLightingMode(void) { return MIOPAN_LIGHTING_FRAGMENT_ALL; }
void MioPan_RendererSetShadowFilter(int v) { s_shadow_filter = v; }
int  MioPan_RendererGetShadowFilter(void) { return s_shadow_filter; }
unsigned int MioPan_RendererGetDebugViewFlags(void) { return s_debug_flags; }
void MioPan_RendererSetExtraPresents(int v) { s_extra_presents = v; }
int  MioPan_RendererGetExtraPresents(void) { return s_extra_presents; }
void MioPan_RendererSetPresentInterpolation(int v) { s_interp = v; }
int  MioPan_RendererGetPresentInterpolation(void) { return s_interp; }
void MioPan_RendererSetGeometryInterpolation(int v) { s_geo_interp = v; }
int  MioPan_RendererGetGeometryInterpolation(void) { return s_geo_interp; }
void MioPan_RendererSetSmoothingMode(int v) { s_smoothing = v; }
int  MioPan_RendererGetSmoothingMode(void) { return s_smoothing; }
int  MioPan_RendererGetRayTracing(void) { return 0; }
void MioPan_RendererGetPresentRect(int *x, int *y, int *w, int *h)
{
    if (x) *x = 0;
    if (y) *y = 0;
    if (w) *w = 960;
    if (h) *h = 544;
}

}
