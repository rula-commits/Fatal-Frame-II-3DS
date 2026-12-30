/* The movies' pictures: decoded by FFmpeg (vita/media/movie_vita.cpp) as separate
 * brightness and colour planes, turned into a texture by the 3DS's own converter
 * (Y2R), or here when the console will not lend it. */
#include "gfx_3ds.h"

#include <3ds.h>
#include <citro3d.h>
#include <stdlib.h>
#include <string.h>

extern void VitaLog(const char *fmt, ...);

namespace
{
/* Texture sizes are powers of two; a 640x448 film decoded at half size fits. */
constexpr int kTexW = 512, kTexH = 256, kFilms = 4;
C3D_Tex  s_tex[kFilms];
GfxTex   s_gfx[kFilms];
uint8_t *s_planes; /* linear: the converter reads it itself */
int      s_now = -1;
bool     s_ready, s_chip;
Handle   s_done;
unsigned s_shown;
u64      s_ticks;

int Clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* The converter's job done slowly, in the texture's own order of 8x8 blocks. */
void Convert(uint8_t *out, const uint8_t *y, const uint8_t *u, const uint8_t *v, int w, int h)
{
    for (int by = 0; by < h; by += 8)
    {
        for (int bx = 0; bx < w; bx += 8)
        {
            uint8_t *o = out + ((by / 8) * (kTexW / 8) + bx / 8) * 192;
            for (int i = 0; i < 64; i++, o += 3)
            {
                const int x = bx + ((i & 1) | ((i >> 1) & 2) | ((i >> 2) & 4));
                const int r = by + (((i >> 1) & 1) | ((i >> 2) & 2) | ((i >> 3) & 4));
                const int l = (y[r * w + x] - 16) * 298 + 128, c = (r / 2) * (w / 2) + x / 2;
                const int cb = u[c] - 128, cr = v[c] - 128;
                o[2] = (uint8_t)Clamp((l + 409 * cr) >> 8);
                o[1] = (uint8_t)Clamp((l - 100 * cb - 208 * cr) >> 8);
                o[0] = (uint8_t)Clamp((l + 516 * cb) >> 8);
            }
        }
    }
}

bool ConvertOnChip(uint8_t *out, const uint8_t *y, const uint8_t *u, const uint8_t *v, int w, int h)
{
    Y2RU_ConversionParams p{};
    p.input_format = INPUT_YUV420_INDIV_8;
    p.output_format = OUTPUT_RGB_24;
    p.rotation = ROTATION_NONE;
    p.block_alignment = BLOCK_8_BY_8;
    p.input_line_width = (s16)w;
    p.input_lines = (s16)h;
    p.standard_coefficient = COEFFICIENT_ITU_R_BT_601_SCALING;
    p.alpha = 0xff;
    const int row = w * 8 * 3; /* a row of blocks */
    svcClearEvent(s_done);
    if (R_FAILED(Y2RU_SetConversionParams(&p)) ||
        R_FAILED(Y2RU_SetSendingY(y, w * h, (s16)w, 0)) ||
        R_FAILED(Y2RU_SetSendingU(u, w * h / 4, (s16)(w / 2), 0)) ||
        R_FAILED(Y2RU_SetSendingV(v, w * h / 4, (s16)(w / 2), 0)) ||
        R_FAILED(Y2RU_SetReceiving(out, w * h * 3, (s16)row, (s16)((kTexW - w) * 8 * 3))) ||
        R_FAILED(Y2RU_StartConversion()))
    {
        return false;
    }
    if (svcWaitSynchronization(s_done, 50 * 1000 * 1000) != 0)
    {
        Y2RU_StopConversion();
        return false;
    }
    return true;
}
} // namespace

extern "C" {

void PortMovieBegin(void)
{
    s_now = -1;
    s_shown = 0;
    s_ticks = 0;
    if (s_ready)
    {
        return;
    }
    s_planes = (uint8_t *)linearAlloc(kTexW * kTexH * 3 / 2);
    int made = 0;
    while (s_planes != nullptr && made < kFilms && C3D_TexInit(&s_tex[made], kTexW, kTexH, GPU_RGB8))
    {
        C3D_TexSetFilter(&s_tex[made], GPU_LINEAR, GPU_LINEAR);
        s_gfx[made] = GfxTex{};
        s_gfx[made].tex = &s_tex[made];
        s_gfx[made].uscale = 1.0f / 1024.0f; /* the game's page, twice this size */
        s_gfx[made].vscale = 1.0f / 512.0f;
        s_gfx[made].w = kTexW;
        s_gfx[made].h = kTexH;
        made++;
    }
    s_ready = made == kFilms;
    if (!s_ready)
    {
        while (made > 0) C3D_TexDelete(&s_tex[--made]);
        linearFree(s_planes);
        s_planes = nullptr;
        VitaLog("movie: no memory for its pictures, sound only");
        return;
    }
    const Result r = y2rInit();
    s_chip = R_SUCCEEDED(r) && R_SUCCEEDED(Y2RU_SetTransferEndInterrupt(true)) &&
             R_SUCCEEDED(Y2RU_GetTransferEndEvent(&s_done));
    VitaLog("movie: begins; colours by %s (%08lx)", s_chip ? "the converter chip" : "the main core", (unsigned long)r);
}

void PortMovieEnd(void)
{
    if (!s_ready)
    {
        return;
    }
    if (s_shown)
    {
        VitaLog("movie: %u pictures turned into colours, %lu us each", s_shown,
                (unsigned long)(s_ticks / s_shown * 1000000 / SYSCLOCK_ARM11));
    }
    GfxDrain(); /* nothing noted uses them after this */
    if (s_chip)
    {
        svcCloseHandle(s_done);
        y2rExit();
    }
    for (C3D_Tex &t : s_tex) C3D_TexDelete(&t);
    linearFree(s_planes);
    s_planes = nullptr;
    s_ready = s_chip = false;
    s_now = -1;
}

int PortMoviePicture(const uint8_t *const plane[3], const int stride[3], int w, int h)
{
    if (!s_ready || w <= 0 || h <= 0)
    {
        return 0;
    }
    const u64 from = svcGetSystemTick();
    if (w > kTexW) w = kTexW;
    if (h > kTexH) h = kTexH;
    w &= ~15;
    h &= ~7;
    uint8_t *to[3] = {s_planes, s_planes + w * h, s_planes + w * h * 5 / 4};
    for (int p = 0; p < 3; p++)
    {
        const int pw = p ? w / 2 : w, ph = p ? h / 2 : h;
        for (int row = 0; row < ph; row++)
        {
            memcpy(to[p] + row * pw, plane[p] + row * stride[p], (size_t)pw);
        }
    }
    const int next = (s_now + 1) % kFilms;
    uint8_t  *out = (uint8_t *)s_tex[next].data;
    if (s_chip)
    {
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_planes, w * h * 3 / 2);
        if (!ConvertOnChip(out, to[0], to[1], to[2], w, h))
        {
            VitaLog("movie: the converter chip stopped answering");
            y2rExit();
            s_chip = false;
        }
    }
    if (!s_chip)
    {
        Convert(out, to[0], to[1], to[2], w, h);
        svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)out, s_tex[next].size);
    }
    s_now = next;
    s_shown++;
    s_ticks += svcGetSystemTick() - from;
    return 1;
}

GfxTex *PortMovieTexture(void) { return s_now >= 0 ? &s_gfx[s_now] : nullptr; }
}
