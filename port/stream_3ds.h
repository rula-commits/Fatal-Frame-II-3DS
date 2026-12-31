/* A moving mesh (a character) written once, straight into the memory the chip
 * reads, with no lists in between. */
#pragma once
#include <math.h>
#include <string.h>
#include "gfx_3ds.h"

struct PortStream
{
    GfxVtx   *v;
    uint16_t *idx;
    int8_t   *normals; /* NULL when unlit */
    GfxTex   *tex;     /* NULL draws flat colour */
    int       base;    /* the first of its vertices, from v; what its indices count from */
    float     us, vs;  /* game texel coordinates -> texture coordinates */
};

/* tex0 is a sceGsTex0, lights a MioPanLightState or NULL.  False when nothing
 * is to be drawn; else fill the arrays and call PortStreamDraw. */
bool PortStreamBegin(PortStream *s, const void *tex0, const void *held, int vertices, int indices,
                     bool lit);
void PortStreamDraw(const PortStream *s, const float *world, const void *lights, int vertices,
                    int indices);

/* RGB 0..2 (1 = unchanged), alpha 0..1; anything not finite counts as 1.
 * Compares floats' bits and clamps as integers: VFP compares are slow here. */
inline bool NotFinite(const float *p)
{
    uint32_t bits;
    memcpy(&bits, p, 4);
    return (bits & 0x7f800000u) == 0x7f800000u;
}
template <int SCALE2> inline uint8_t MeshByte(const float *p) /* SCALE2 = twice the scale */
{
    const float scale = SCALE2 * 0.5f;
    const float v = NotFinite(p) ? 1.0f : *p;
    const int   x = (int)(v * scale + 0.5f);
    return (uint8_t)(x < 0 ? 0 : (x > 255 ? 255 : x));
}
inline void PackNormal(int8_t *out, const float *n)
{
    float len = n != nullptr ? n[0] * n[0] + n[1] * n[1] + n[2] * n[2] : 0.0f;
    const float k = len > 0.0f && len - len == 0.0f ? 127.0f / sqrtf(len) : 0.0f;
    for (int c = 0; c < 3; c++)
    {
        out[c] = k != 0.0f ? (int8_t)(n[c] * k) : 0;
    }
    out[3] = 0;
}
