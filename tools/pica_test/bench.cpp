// The port's own drawing (port/gfx_3ds.cpp, renderqueue_3ds.c, citro3d) on a PC: its command lists go
// to the software PICA200 of CitroGX (github.com/EstebanPdN/CitroGX, MIT).  Made-up shapes, no game data.
#include "pica.hpp"
#include "../../port/gfx_3ds.h"
#include "../../port/draw_core_3ds.h"
#include "../../port/present_3ds.h"
#include <3ds.h>
#include <sys/mman.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static pica::Memory g_mem;
static pica::Gpu    g_gpu(g_mem);
static u8 *g_vram, *g_lin;
static u32 g_vram_at[2] = {0, 3u << 20}, g_lin_at;
static const u32 kLin = 64u << 20;
void VitaLog(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
extern "C" {
u32 __ctru_linear_heap, __ctru_linear_heap_size;
static u32 Phys(const void *p) { u8 *b = (u8 *)p; if (b >= g_vram && b < g_vram + (6u << 20)) return 0x18000000 + (b - g_vram);
    if (b >= g_lin && b < g_lin + kLin) return 0x20000000 + (b - g_lin); return 0; }
u32 osConvertVirtToPhys(const void *p) { return Phys(p); }
void *linearMemAlign(size_t n, size_t a) { g_lin_at = (g_lin_at + a - 1) & ~(a - 1); void *p = g_lin + g_lin_at; g_lin_at += n; return p; }
void *linearAlloc(size_t n) { return linearMemAlign(n, 128); }
void linearFree(void *) {}
u32 linearSpaceFree(void) { return kLin - g_lin_at; }
void *vramAllocAt(size_t n, vramAllocPos w) { for (int b = 0; b < 2; b++) if (w & (b + 1)) { u32 a = (g_vram_at[b] + 127) & ~127u;
    if (a + n <= (b + 1) * (3u << 20)) { g_vram_at[b] = a + n; return g_vram + a; } } return nullptr; }
void *vramAlloc(size_t n) { return vramAllocAt(n, VRAM_ALLOC_ANY); }
void vramFree(void *) {}
void *vramMemAlignAt(size_t n, size_t, vramAllocPos w) { return vramAllocAt(n, w); }
void *vramMemAlign(size_t n, size_t) { return vramAlloc(n); }
Result GSPGPU_FlushDataCache(const void *, u32) { return 0; }
Result svcFlushProcessDataCache(Handle, u32, u32) { return 0; }
u64 svcGetSystemTick(void) { static u64 t; return t += 1000; }
void svcSleepThread(s64) {}
void svcBreak(UserBreakType) { abort(); }
void LightLock_Init(LightLock *) {} void LightLock_Lock(LightLock *) {} void LightLock_Unlock(LightLock *) {}
void aptHook(aptHookCookie *, aptHookFn, void *) {} void aptUnhook(aptHookCookie *) {}
void gspSetEventCallback(GSPGPU_Event, ThreadFunc, void *, bool) {}
void gspWaitForEvent(GSPGPU_Event, bool) {}
GSPGPU_Event gspWaitForAnyEvent(void) { return GSPGPU_EVENT_VBlank0; }
void gfxScreenSwapBuffers(gfxScreen_t, bool) {}
u8 *gfxGetFramebuffer(gfxScreen_t, gfx3dSide_t, u16 *, u16 *) { return g_lin; }
GSPGPU_FramebufferFormat gfxGetScreenFormat(gfxScreen_t) { return GSP_BGR8_OES; }
bool gfxIsWide(void) { return false; }
double osTickCounterRead(const TickCounter *) { return 1.0; }
void gxCmdQueueClear(gxCmdQueue_s *) {} void gxCmdQueueRun(gxCmdQueue_s *) {} void gxCmdQueueStop(gxCmdQueue_s *) {}
bool gxCmdQueueWait(gxCmdQueue_s *, s64) { return true; } void GX_BindQueue(gxCmdQueue_s *) {} void gxCmdQueueAdd(gxCmdQueue_s *, const gxCmdEntry_s *) {}
Result GX_ProcessCommandList(u32 *w, u32 n, u8) { g_gpu.list(w, n / 4); return 0; }
Result GX_MemoryFill(u32 *a, u32 av, u32 *ae, u16 ac, u32 *b, u32 bv, u32 *be, u16 bc) {
    auto f = [](u32 *p, u32 *e, u32 v, u16 c) { if (!p) return; for (u8 *q = (u8 *)p; q < (u8 *)e;) { int n = (c >> 8 & 3) == 2 ? 4 : (c >> 8 & 3) == 1 ? 3 : 2; memcpy(q, &v, n); q += n; } };
    f(a, ae, av, ac); f(b, be, bv, bc); return 0; }
static u8 *g_shown; static int g_rows;
Result GX_DisplayTransfer(u32 *in, u32, u32 *, u32 dim, u32) { g_shown = (u8 *)in; g_rows = dim >> 16; return 0; }
Result GX_TextureCopy(u32 *, u32, u32 *, u32, u32, u32) { return 0; }
void *PresentTake(int) { return g_lin; } void PresentInit(void) {} void PresentVBlank(void) {} void PresentDrawn(void) {}
void PresentStop(void) {} const u8 *PresentLast(int *) { return nullptr; }
int DrawCoreStart(void) { return -1; } int DrawCoreOn(void) { return 1; } void DrawCoreSetOn(int) {}
static DrawFn g_fn; static std::vector<u64> g_call(8192);
void *DrawCoreAlloc(DrawFn fn, u32) { g_fn = fn; return g_call.data(); }
void DrawCoreSend(int) { g_fn(g_call.data()); }
u32 DrawCoreMark(void) { return 0; } void DrawCoreWait(u32) {} void DrawCoreDrain(void) {}
}
// ---- pictures and shapes
static unsigned Mor(unsigned x, unsigned y) { unsigned r = 0; for (int i = 0; i < 3; i++) r |= (x >> i & 1) << (2 * i) | (y >> i & 1) << (2 * i + 1); return r; }
struct Pic { int w, h; std::vector<u8> p; };
static Pic Grab(const u8 *b, int w, int rows, bool turn) { // tiled RGBA8; turned as the screen is
    Pic o{turn ? rows : w, turn ? w : rows, {}}; o.p.resize(o.w * o.h * 3);
    for (int y = 0; y < rows; y++) for (int x = 0; x < w; x++) { const u8 *q = b + (((y >> 3) * (w >> 3) + (x >> 3)) * 64 + Mor(x & 7, y & 7)) * 4;
        const int ox = turn ? y : x, oy = turn ? w - 1 - x : rows - 1 - y; for (int k = 0; k < 3; k++) o.p[(oy * o.w + ox) * 3 + k] = q[3 - k]; }
    return o; }
static void Save(const char *n, const Pic &p) { FILE *f = fopen(n, "wb"); fprintf(f, "P6 %d %d 255\n", p.w, p.h); fwrite(p.p.data(), 1, p.p.size(), f); fclose(f); }
struct Mesh { std::vector<GfxStaticVtx> v; std::vector<u16> i; std::vector<s8> n; unsigned id; float box[6]; };
static void Quad(Mesh &m, const float (*c)[3], const float *n) { const int b = m.v.size(); static const float uv[4][2] = {{0, 0}, {4, 0}, {0, 4}, {4, 4}};
    for (int k = 0; k < 4; k++) { m.v.push_back({c[k][0], c[k][1], c[k][2], uv[k][0], uv[k][1]}); for (int j = 0; j < 3; j++) m.n.push_back((s8)lrintf(n[j] * 127)); m.n.push_back(0); }
    for (int k : {0, 1, 2, 2, 1, 3}) m.i.push_back(b + k); }
static void Box(Mesh &m, float x0, float y0, float z0, float x1, float y1, float z1) { const float X[2] = {x0, x1}, Y[2] = {y0, y1}, Z[2] = {z0, z1};
    for (int a = 0; a < 3; a++) for (int s = 0; s < 2; s++) { float c[4][3], n[3] = {}; n[a] = s ? 1 : -1; const int u = (a + 1) % 3, w = (a + 2) % 3;
        for (int k = 0; k < 4; k++) { int at[3]; at[a] = s; at[u] = s ? k & 1 : k >> 1; at[w] = s ? k >> 1 : k & 1; c[k][0] = X[at[0]]; c[k][1] = Y[at[1]]; c[k][2] = Z[at[2]]; } Quad(m, c, n); } }
static void Mul(float *o, const float *a, const float *b) { float r[16]; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { r[i * 4 + j] = 0; for (int k = 0; k < 4; k++) r[i * 4 + j] += a[i * 4 + k] * b[k * 4 + j]; } memcpy(o, r, 64); }
static void Look(float *v, const float *e, const float *t, float *fw = nullptr) { // the game's: x right, y down, z ahead
    float f[3] = {t[0] - e[0], t[1] - e[1], t[2] - e[2]}; float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]); for (float &q : f) q /= l; if (fw) memcpy(fw, f, 12);
    float r[3] = {f[2], 0, -f[0]}; l = sqrtf(r[0] * r[0] + r[2] * r[2]); if (l < 1e-6f) r[0] = l = 1; for (float &q : r) q /= l;
    const float u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
    const float m[16] = {r[0], u[0], f[0], 0, r[1], u[1], f[1], 0, r[2], u[2], f[2], 0, 0, 0, 0, 1}; memcpy(v, m, 64);
    for (int c = 0; c < 3; c++) v[12 + c] = -(e[0] * v[c] + e[1] * v[4 + c] + e[2] * v[8 + c]); }
static GfxLights Flat() { GfxLights l{}; l.reg[0][0] = l.reg[0][1] = l.reg[0][2] = 12; l.reg[0][3] = 255; l.reg[1][1] = -0.6f; l.reg[1][0] = 0.5f; l.reg[1][2] = -0.6f; for (int k = 0; k < 3; k++) l.reg[7][k] = 90; return l; }

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "."; char name[256];
    g_vram = (u8 *)mmap((void *)0x1F000000, 6u << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0); /* citro3d looks at the address */
    g_lin = (u8 *)mmap(nullptr, kLin, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    g_mem.map(0x18000000, g_vram, 6u << 20); g_mem.map(0x20000000, g_lin, kLin);
    if (!GfxInit()) return 1;
    std::vector<u32> t(64 * 64); for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) { const int g = 70 + ((x / 8 + y / 8) & 1) * 40 + ((x * 7 + y * 13) % 11); t[y * 64 + x] = 0xff000000 | (g * 7 / 10) << 16 | (g * 8 / 10) << 8 | g; }
    GfxTex wood; if (!GfxTexCreate(&wood, t.data(), 64, 64)) return 2;
    Mesh parts[4]; for (int z = 0; z < 32; z++) for (int x = 0; x < 32; x++) { const float X = -1200 + x * 75, Z = -1200 + z * 75; // a floor of 2048 triangles, uneven, as rooms have
        const auto h = [](int a, int b) { return (float)((a * 7 + b * 5) % 4); }; const float c[4][3] = {{X, h(x, z), Z}, {X + 75, h(x + 1, z), Z}, {X, h(x, z + 1), Z + 75}, {X + 75, h(x + 1, z + 1), Z + 75}}, n[3] = {0, -1, 0}; Quad(parts[0], c, n); }
    Box(parts[1], -1200, -900, 700, 1200, 10, 760); Box(parts[2], 330, -260, 80, 620, 0, 380); Box(parts[3], -900, -120, -500, -700, 0, -300);
    for (Mesh &m : parts) m.id = GfxStaticCreate(m.v.data(), m.v.size(), m.i.data(), m.i.size(), m.n.data());
    Mesh her; Box(her, -45, -150, -30, -10, 0, 20); Box(her, 10, -150, -30, 45, 0, 20); Box(her, -55, -300, -35, 55, -150, 25); Box(her, -100, -290, -20, -62, -160, 15); Box(her, 62, -290, -20, 100, -160, 15); Box(her, -38, -390, -35, 38, -310, 30);
    static const float same[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    int bad = 0;
    std::vector<Pic> out;
    for (int wide = 0; wide < 2; wide++) for (int on = 0; on < 3; on++) { // plain, shadows, shadows with every triangle
        GfxSetWide(wide); g_shadow_pieces = g_shadow_drawn = g_shadow_all = 0; g_shadow_whole = on == 2;
        GfxBeginFrame();
        float view[16], proj[16] = {}; const float eye[3] = {-380, -720, -1150}, at[3] = {40, -120, 80}; Look(view, eye, at);
        const float n = 10, f = 6000, h = 1.55f; proj[0] = h * 0.75f; proj[5] = -h; proj[10] = -n / (f - n); proj[11] = 1; proj[14] = f * n / (f - n);
        GfxSetCamera(view, proj); GfxSetBlend(0x44); GfxSetDepthWrite(true);
        const float fog[4] = {60, 255, 40, 200000}; GfxSetFog(true, fog, 0x201810);
        GfxLights L = Flat(); GfxSetLights(&L);
        for (Mesh &m : parts) { u8 *c = (u8 *)GfxFrameAlloc(m.v.size() * 4); for (size_t i = 0; i < m.v.size(); i++) { c[i * 4] = c[i * 4 + 1] = c[i * 4 + 2] = 30; c[i * 4 + 3] = 255; } GfxStaticDraw(&wood, same, m.id, 0, m.v.size(), 0, m.i.size(), c); }
        for (int who = 0; on && who < 2; who++) {
            float place[16]; memcpy(place, same, 64); place[12] = who ? 170 : -170; place[14] = who ? 180 : 60;
            const float mid[3] = {place[12], -195, place[14]}, sun[3] = {who ? -0.45f : -0.5f, -0.75f, -0.45f}; float e2[3]; for (int k = 0; k < 3; k++) e2[k] = mid[k] + sun[k] * 1000;
            float lv[16], lp[16] = {}; Look(lv, e2, mid); lp[0] = 1 / 230.0f; lp[5] = -1 / 230.0f; lp[10] = -1 / 4000.0f; lp[14] = 1; lp[15] = 1;
            GfxSetCamera(lv, lp); GfxShadowBegin();
            GfxVtx *v = (GfxVtx *)GfxFrameAlloc(her.v.size() * sizeof(GfxVtx)); u16 *ix = (u16 *)GfxFrameAlloc(her.i.size() * 2);
            for (size_t i = 0; i < her.v.size(); i++) v[i] = {her.v[i].x, her.v[i].y, her.v[i].z, 0, 0, 0, 0, 0, 0}; memcpy(ix, her.i.data(), her.i.size() * 2);
            GfxShadowCast(place, v, ix, her.i.size()); GfxShadowEnd(); GfxSetCamera(view, proj);
            float d = 0; for (int k = 0; k < 3; k++) d += sun[k] * (mid[k] + sun[k] * 40);
            const float plane[4] = {-sun[0], -sun[1], -sun[2], d}; GfxShadowLight(0.7f, plane, sun);
            for (Mesh &m : parts) GfxShadowDraw(same, m.id, 0, m.v.size(), 0, m.i.size());
        }
        if (on) GfxShadowsDone();
        for (int who = 0; who < 2; who++) { float place[16]; memcpy(place, same, 64); place[12] = who ? 170 : -170; place[14] = who ? 180 : 60;
            GfxVtx *v = (GfxVtx *)GfxFrameAlloc(her.v.size() * sizeof(GfxVtx)); u16 *ix = (u16 *)GfxFrameAlloc(her.i.size() * 2); s8 *nn = (s8 *)GfxFrameAlloc(her.n.size());
            for (size_t i = 0; i < her.v.size(); i++) v[i] = {her.v[i].x, her.v[i].y, her.v[i].z, 0, 0, 40, (u8)(who ? 20 : 25), (u8)(who ? 20 : 35), 255}; memcpy(ix, her.i.data(), her.i.size() * 2); memcpy(nn, her.n.data(), her.n.size());
            GfxDrawMesh(nullptr, place, v, ix, her.i.size(), nn); }
        GfxBrighten(2.0f);
        GfxVtx *q = GfxTriangles(nullptr, false, false, 6, 0); static const float c6[6][2] = {{45, 5}, {105, 5}, {45, 12}, {45, 12}, {105, 5}, {105, 12}}; for (int i = 0; i < 6; i++) q[i] = {c6[i][0], c6[i][1], 0.5f, 0, 0, 200, 60, 50, 255};
        GfxEndFrame();
        out.push_back(Grab(g_shown, 240, g_rows, true));
        snprintf(name, sizeof name, "%s/%s_%s.ppm", dir, wide ? "wide" : "normal", on == 2 ? "whole" : on ? "shadows" : "plain"); Save(name, out.back());
        printf("%s: %d columns, %u pieces darkened, %u of %u triangles\n", name, g_rows, g_shadow_pieces, g_shadow_drawn, g_shadow_all);
        if (on == 1 && g_shadow_drawn * 4 > g_shadow_all) { puts("too much of the room is drawn again"); bad++; }
    }
    for (int w = 0; w < 2; w++) { const Pic &a = out[w * 3], &b = out[w * 3 + 1]; if (b.p != out[w * 3 + 2].p) { puts("leaving triangles out changed the picture"); bad++; } long darker = 0, lighter = 0; for (size_t i = 0; i < a.p.size(); i++) { darker += b.p[i] + 3 < a.p[i]; lighter += b.p[i] > a.p[i] + 3; }
        printf("%s: %.1f%% darker, %ld lighter\n", w ? "wide" : "normal", 100.0 * darker / a.p.size(), lighter); if (darker == 0 || lighter > 0) bad++;
        const int px = a.w * 0.434f, py = 110; if (memcmp(&a.p[(py * a.w + px) * 3], &b.p[(py * a.w + px) * 3], 3)) { puts("the figure changed colour"); bad++; } }
    Save((std::string(dir) + "/map.ppm").c_str(), Grab(g_vram, 8, 8, false));
    for (auto &m : g_gpu.missing()) printf("not modelled: %s\n", m.c_str());
    for (auto &m : g_gpu.broken()) { printf("BREAKS A CHIP RULE: %s\n", m.c_str()); bad++; }
    printf(bad ? "FAILED\n" : "passed\n"); return bad != 0; }
