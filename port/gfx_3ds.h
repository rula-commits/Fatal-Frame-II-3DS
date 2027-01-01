/* Drawing on the 3DS top screen with citro3d, 4:3 (320x240) with black bars at
 * the sides.  2D coordinates are screen pixels; 3D uses the game's own camera. */
#pragma once
#include <stdint.h>

struct GfxTex
{
    void    *tex; /* C3D_Tex, kept opaque so game code needs no 3DS headers */
    float    uscale, vscale; /* game texels -> texture coordinates */
    uint32_t bytes;
    uint32_t last_frame;
    /* for the log: a sum of the pixels as they arrived, size and format */
    uint32_t crc;
    uint16_t w, h;
    uint8_t  kind;
    uint8_t  levels; /* smaller copies kept beside it */
    uint8_t  screen; /* a copy of the screen: its opacity means nothing */
};

struct GfxVtx
{
    float   x, y, z, u, v;
    uint8_t r, g, b, a;
};

/* C linkage: game code and 3DS code disagree on what uint32_t is. */
extern "C" {

bool     GfxInit(void);
void     GfxBeginFrame(void);
float    GfxLastChipMs(void);
/* 1: draw 800 columns wide (each eye's 400 shown as 800); from the next picture. */
void     GfxSetWide(int on);
/* Waits until the chip has drawn the frame before this one (GfxEndFrame does it
 * too); apart so the wait can be timed. */
void GfxWaitForChip(void);
/* Average chip time per frame since the last call, and the fullest the command
 * buffer has been (0..1). */
/* chip_wait: system ticks / 64 spent waiting for the chip since the last call. */
void GfxTakeStats(float *chip_ms, float *command_peak, uint32_t *chip_wait);
void     GfxEndFrame(void);
bool     GfxRecording(void);
uint32_t GfxFrame(void);

/* rgba: w*h pixels, bytes R,G,B,A.  False when there is no memory for it. */
bool GfxTexCreate(GfxTex *t, const uint32_t *rgba, int w, int h);
void GfxTexDestroy(GfxTex *t);
/* textures made so far: opaque, with holes, with see-through shades */
void GfxTexCounts(unsigned n[3]);
/* Textures made from now on are 16-bit (1) or 32-bit as before (0). */
void GfxSetTex16(int on);
/* Whole textures and their smaller copies, or the half-size ones; at once. */
void GfxSetSharp(int level); /* 0 half size, 1 sharp, 2 sharpest */
uint32_t GfxFreeMemory(void);
int  GfxCanSharp(void); /* is there memory for it (the .cia) */
/* Writes every flat drawing of the next frame to the log. */
void GfxDumpFrame(void);
/* The next picture, all its shapes and textures, to sdmc:/fatalframe2/pictureN.bin. */
void GfxSavePicture(void);
int  GfxSavedPicture(void); /* N once when it is written, -1 if it failed, else 0 */

/* The PS2 registers as the game sets them. */
void GfxSetBlend(unsigned long long alpha_reg);
void GfxSetAlphaTest(unsigned long long test_reg);
void GfxSetScissor(unsigned long long scissor_reg);

/* Multiplies what has been drawn so far this frame by `gain`, if any of it is 3D. */
void GfxBrighten(float gain);

/* Room for `count` vertices (triangles), or NULL.  `t` NULL draws flat colour. */
/* depth: 0 on top of all, 1 behind what is nearer, 2 that and hides what is further. */
GfxVtx *GfxTriangles(GfxTex *t, bool repeat_u, bool repeat_v, int count, int depth);

/* ---- 3D.  Matrices are row-vector, row-major, as the game keeps them; the
 * projection runs near -> w, far -> 0. ---- */
void GfxSetCamera(const float *view, const float *projection);
/* fog = fMin, fMax, FA, FB on the GS scale (0..255). */
void GfxFinish(void); /* waits for the chip, before the program ends */
void GfxSetFog(bool on, const float *fog, uint32_t rgb);
void GfxResumeFog(void);
void GfxResumeCamera(void);
int  GfxPointHidden(int slot, const float *point); /* 1 hidden, 0 clear, -1 not known */
/* Copies of the screen, 256x1024, turned on their side like the screen itself.
 * GfxShotLive: the picture as drawn so far, by the chip; GfxShotLast: the newest
 * finished one.  `keep` picks which of the two places it goes to.  NULL: no room. */
GfxTex *GfxShotLive(unsigned in_use);
GfxTex *GfxShotLast(int keep, int *columns);
int     GfxShotIndex(const GfxTex *t);
int     GfxColumns(void);
bool    GfxDrewSomething(void);
/* Shadows: Begin, the light's camera already set; Cast for each part of the
 * character; End; the scene's camera set again; Light; Draw for each piece of the
 * room drawn before in this picture that the shadow can reach; Done, once. */
void GfxShadowBegin(void);
void GfxShadowCast(const float *world, const GfxVtx *v, const uint16_t *idx, int count);
void GfxShadowEnd(void);
void GfxShadowLight(float dark, const float *plane, const float *to_light);
void GfxShadowDraw(const float *world, unsigned id, int first_vertex, int vertex_count, int first_index,
                   int index_count);
void GfxShadowsDone(void);
extern unsigned g_shadow_pieces, g_shadow_drawn, g_shadow_all;
extern int      g_shadow_whole;
extern unsigned long long g_chip_since;
extern unsigned g_no_mist[2]; /* 3D pieces drawn with the mist off; set to none */
void GfxSetDepth(unsigned long long test_reg);
void GfxSetDepthWrite(bool write);

/* The PS2's light image for lit draws, in the order of the shader's registers:
 * ambient (w = 255); directional: direction, half vector, diffuse, specular;
 * spot: position, direction, diffuse, specular, (bTimes, intens, intensB);
 * point: position, diffuse, specular, (bTimes).  Three lights of each. */
#define GFX_LIGHT_REGS 40
struct GfxLights
{
    float reg[GFX_LIGHT_REGS][4];
    int   spot, point;
};
/* NULL: the colours given are the colours drawn.  Otherwise the chip lights
 * each vertex, adding to the colour given, and draws need normals. */
void GfxSetLights(const GfxLights *lights);
/* The same; two calls with one stamp have the same lights. */
void GfxSetLightsStamped(const GfxLights *lights, unsigned stamp);

/* Ways of saving time, together or alone; from the next picture. */
enum { GFX_JOIN = 1, /* shapes with nothing changed in between are one draw */
       GFX_CULL = 2, /* parts of a room that are off the picture are left out */
       GFX_LIGHT = 4, /* the shorter lighting program */
       /* for the speed test only: what does the chip's time go to? */
       GFX_NO_DOTS = 8,   /* shapes are worked out, but only a corner is painted */
       GFX_NO_TEX = 16, GFX_NO_MIST = 32, GFX_NO_BRIGHT = 64, GFX_NO_PEOPLE = 128, GFX_NO_ROOMS = 256,
       GFX_NO_ROOM_TEX = 512, /* solid textures of rooms only: those ETC1 could take */
       /* shadows: outlines not drawn into the map; not laid on the room; laid, but not painted */
       GFX_NO_CAST = 1024, GFX_NO_LAY = 2048, GFX_NO_LAY_DOTS = 4096,
       /* the way of tests 41 to 58: whole triangles; the same without reading the outline */
       GFX_LAY_WHOLE = 8192, GFX_LAY_NO_MAP = 16384 };
int  GfxWideNow(void); /* what the last picture was drawn with */
/* For the speed test: when the game's core worked, and for how long the chip drew meanwhile (ms, added up). */
void  GfxCoreWorked(unsigned long long from, unsigned long long to);
float GfxChipShared(void);
float GfxHandOverMs(void); /* of the last picture: from the drawing's end to its copy's */
void GfxSetFast(int parts);
int  GfxFast(void);
extern unsigned g_sent, g_noted, g_tris; /* draws the chip got, draws asked for, triangles; set to none */
extern unsigned g_sent_all, g_tris_all;  /* the same, never set to none */
extern uint32_t g_chip_idle_all;         /* waiting for the chip, system ticks / 64 */
bool GfxMeshAlloc(int vertices, int indices, bool lit, GfxVtx **v, uint16_t **idx, int8_t **normals, int *base);
uint8_t *GfxRoomColours(unsigned mesh, int first_vertex, int vertices, int *origin);

/* Per-frame memory the graphics chip can read, or NULL. */
void *GfxFrameAlloc(uint32_t bytes);
/* ---- the drawing core (draw_core_3ds.h) ----
 * The calls above are noted by the game thread and carried out on another core.
 * Work that only turns the game's numbers into the chip's can go there too:
 * GfxJob gives room for what it needs, GfxJobSend hands it over, and the job
 * uses only the GfxNow calls. */
void  GfxSetDrawCore(int on);
/* Waits until everything noted has been carried out and the chip is idle. */
void  GfxDrain(void);
void *GfxJob(void (*fn)(void *), uint32_t bytes);
void  GfxJobSend(void);
/* A 3D draw with this texture is noted by a job. */
void  GfxMark3D(GfxTex *t);
void  GfxNowSetLights(const GfxLights *lights);

/* Indexed triangles; `v` and `idx` come from GfxFrameAlloc.  world may be NULL. */
/* normals: x, y, z, 0 per vertex as signed bytes, for lit draws. */
void GfxDrawMesh(GfxTex *t, const float *world, const GfxVtx *v, const uint16_t *idx, int count,
                 const int8_t *normals);

struct GfxStaticVtx
{
    float x, y, z, u, v;
};
/* Geometry that stays put (rooms).  0 when there is no memory. */
unsigned GfxStaticCreate(const GfxStaticVtx *v, int vertices, const uint16_t *idx, int indices,
                         const int8_t *normals);
void     GfxStaticRelease(unsigned id);
/* colours: r, g, b (128 = unchanged), a (255 = opaque) per vertex of the range,
 * from GfxFrameAlloc. */
void GfxStaticDraw(GfxTex *t, const float *world, unsigned id, int first_vertex, int vertex_count,
                   int first_index, int index_count, const uint8_t *colours);
void GfxNowStaticDraw(GfxTex *t, const float *world, unsigned id, int first_vertex,
                      int vertex_count, int first_index, int index_count, const uint8_t *colours,
                      int origin);
}
