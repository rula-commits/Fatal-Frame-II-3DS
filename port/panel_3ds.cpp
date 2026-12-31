/* The bottom screen's menu: old paper, ink, and dark wood.  Everything on it is
 * worked out here; none of it comes from the game.  See panel_3ds.h. */
#include "panel_3ds.h"
#include "panel_font.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace
{
struct Rgb { int r, g, b; };
constexpr Rgb kInk = {54, 34, 26}, kFaint = {128, 101, 74}, kRed = {128, 24, 26}, kPale = {236, 222, 188},
              kLight = {222, 206, 168}, kWood = {40, 26, 20}, kDim = {150, 128, 98};
constexpr int kW = 320, kH = 240, kTabTop = 202;

unsigned short *s_fb;
unsigned short  s_paper[kW * kH]; /* the empty page, made once */
bool            s_made;

inline unsigned short Pack(int r, int g, int b) { return (unsigned short)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3); }
inline unsigned short &At(int x, int y) { return s_fb[x * 240 + 239 - y]; }
inline void Mix(int x, int y, Rgb c, int a) /* a: 0..256 */
{
    if (x < 0 || y < 0 || x >= kW || y >= kH || a <= 0) return;
    unsigned short &p = At(x, y);
    if (a >= 256) { p = Pack(c.r, c.g, c.b); return; }
    const int r = (p >> 11) * 255 / 31, g = (p >> 5 & 63) * 255 / 63, b = (p & 31) * 255 / 31;
    p = Pack(r + (c.r - r) * a / 256, g + (c.g - g) * a / 256, b + (c.b - b) * a / 256);
}
void Fill(int x0, int y0, int x1, int y1, Rgb c, int a = 256)
{
    for (int x = x0; x < x1; x++) for (int y = y0; y < y1; y++) Mix(x, y, c, a);
}

/* ---- the page ------------------------------------------------------------ */
unsigned Hash(int x, int y) { unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u; h = (h ^ h >> 13) * 1274126177u; return h ^ h >> 16; }
float Noise(float x, float y)
{
    const int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    const auto n = [](int a, int b) { return (Hash(a, b) & 1023) / 1023.0f; };
    const float a = n(ix, iy) + (n(ix + 1, iy) - n(ix, iy)) * fx, b = n(ix, iy + 1) + (n(ix + 1, iy + 1) - n(ix, iy + 1)) * fx;
    return a + (b - a) * fy;
}
void MakePaper()
{
    unsigned short *const keep = s_fb;
    s_fb = s_paper;
    for (int x = 0; x < kW; x++)
        for (int y = 0; y < kH; y++)
        {
            float l, r = 208, g = 189, b = 150;
            const int dither = (int)(Hash(x + 999, y) & 3) - 1; /* five bits a colour would show steps */
            if (y >= kTabTop)
            {
                l = 0.75f + 0.45f * Noise(x * 0.018f, y * 0.75f + Noise(x * 0.01f, y * 0.1f) * 3) + 0.10f * Noise(x * 0.2f, y * 2.0f);
                r = 38 * l; g = 25 * l; b = 20 * l;
            }
            else
            {
                const float edge = fminf(fminf((float)x, (float)(kW - 1 - x)), fminf((float)y + 2, (float)(kTabTop - y) + 6));
                l = 0.93f + 0.12f * Noise(x * 0.022f, y * 0.022f) + 0.06f * Noise(x * 0.11f, y * 0.09f) +
                    0.05f * (Noise(x * 0.09f + 40, y * 0.9f) - 0.5f); /* fibres */
                const float wear = edge + 9 * Noise(x * 0.07f + 7, y * 0.07f);
                if (wear < 26) l *= 1 - 0.0011f * (26 - wear) * (26 - wear) * 0.62f;
                const float dx = x - 268, dy = y - 46, d = sqrtf(dx * dx + dy * dy) + 7 * Noise(x * 0.06f, y * 0.06f + 30); /* a cup stood here */
                if (d < 45) l *= d > 40 ? 0.955f : 0.985f;
                r *= l; g *= l * (0.985f + 0.015f * l); b *= l * (0.94f + 0.06f * l);
            }
            const auto c = [&](float v) { const int i = (int)v + dither * 2; return i < 0 ? 0 : i > 255 ? 255 : i; };
            At(x, y) = Pack(c(r), c(g), c(b));
        }
    s_fb = keep;
    s_made = true;
}
void Page()
{
    memcpy(s_fb, s_paper, sizeof(s_paper));
}

/* ---- letters, boxes, a butterfly ----------------------------------------- */
const Glyph *Letter(const Face &f, unsigned char c)
{
    const int i = c == 0xd7 ? 95 : c == 0xb7 ? 96 : c < 32 || c > 126 ? 0 : c - 32;
    return &f.glyph[i];
}
int Width(const Face &f, const char *t)
{
    int w = 0;
    for (; *t; t++) w += Letter(f, (unsigned char)*t)->step;
    return (w + 8) >> 4;
}
void Text(const Face &f, int x, int y, const char *t, Rgb c, int align = 0) /* align: 0 left, 1 middle, 2 right */
{
    int at = (align == 1 ? x - Width(f, t) / 2 : align == 2 ? x - Width(f, t) : x) * 16;
    for (; *t; t++)
    {
        const Glyph   *g = Letter(f, (unsigned char)*t);
        const int      left = ((at + 8) >> 4) + g->x, top = y + g->y;
        const unsigned char *bits = f.bits + g->at;
        for (int i = 0, n = g->w * g->h; i < n; i++)
        {
            const int a = bits[i >> 1] >> (i & 1 ? 4 : 0) & 15;
            if (a) Mix(left + i % g->w, top + i / g->w, c, a * 17 + 1);
        }
        at += g->step;
    }
}
struct Box { int x, y, w, h; };
void Line(int x, int y, int w, int h, Rgb c, int a = 256) { Fill(x, y, x + w, y + h, c, a); }
/* A slip of paper; pressed or chosen, one dipped in red. */
void Slip(const Box &b, bool chosen, bool pressed, bool off = false)
{
    if (chosen || pressed)
    {
        const Rgb c = pressed ? Rgb{96, 14, 18} : kRed;
        for (int y = 0; y < b.h; y++)
            for (int x = 0; x < b.w; x++)
                Mix(b.x + x, b.y + y, c, 226 + (int)(Hash(b.x + x, b.y + y) & 15)); /* the grain shows through */
    }
    else
    {
        Fill(b.x + 2, b.y + 2, b.x + b.w + 1, b.y + b.h + 1, kInk, 50);
        Fill(b.x, b.y, b.x + b.w, b.y + b.h, kLight, off ? 40 : 150);
    }
    const Rgb e = off ? kDim : chosen || pressed ? Rgb{70, 10, 14} : kInk;
    const int a = off ? 130 : 215;
    Line(b.x + 1, b.y, b.w - 2, 1, e, a);
    Line(b.x + 1, b.y + b.h - 1, b.w - 2, 1, e, a);
    Line(b.x, b.y + 1, 1, b.h - 2, e, a);
    Line(b.x + b.w - 1, b.y + 1, 1, b.h - 2, e, a);
    if (b.h > 22 && !off)
    {
        const Rgb in = chosen || pressed ? Rgb{196, 120, 96} : kFaint;
        Line(b.x + 3, b.y + 3, b.w - 6, 1, in, 90);
        Line(b.x + 3, b.y + b.h - 4, b.w - 6, 1, in, 90);
        Line(b.x + 3, b.y + 3, 1, b.h - 6, in, 90);
        Line(b.x + b.w - 4, b.y + 3, 1, b.h - 6, in, 90);
    }
}
void Label(const Box &b, const char *t, bool chosen, bool pressed, const Face &f = kBody, bool off = false)
{
    Slip(b, chosen, pressed, off);
    Text(f, b.x + b.w / 2, b.y + (b.h - f.rise) / 2 - (&f == &kTitle ? 2 : 1), t, off ? kDim : chosen || pressed ? kPale : kInk, 1);
}
/* Two wings a side, seen from above, a little turned. */
void Butterfly(float cx, float cy, float size, Rgb c, int strength, float turn = 0.35f)
{
    const float co = cosf(turn), si = sinf(turn);
    const int   n = (int)size + 2;
    for (int y = -n; y <= n; y++)
        for (int x = -n; x <= n; x++)
        {
            int hit = 0, dark = 0;
            for (int s = 0; s < 4; s++) /* four looks a dot: soft edges */
            {
                const float px = (x + (s & 1) * 0.5f - 0.25f), py = (y + (s >> 1) * 0.5f - 0.25f);
                const float u = (co * px + si * py) / size, v = (-si * px + co * py) / size, w = fabsf(u);
                const auto in = [&](float ox, float oy, float a, float b, float t) {
                    const float dx = w - ox, dy = v - oy, p = cosf(t) * dx + sinf(t) * dy, q = -sinf(t) * dx + cosf(t) * dy;
                    return p * p / (a * a) + q * q / (b * b);
                };
                const float fore = in(0.50f, -0.36f, 0.56f, 0.30f, -0.62f), hind = in(0.36f, 0.34f, 0.38f, 0.27f, 0.75f);
                const float body = w * w / 0.0049f + v * v / 0.16f;
                if (fore < 1 || hind < 1 || body < 1) hit++;
                if (body < 1 || (fore > 0.66f && fore < 1) || (hind > 0.62f && hind < 1)) dark++;
            }
            if (hit) Mix((int)cx + x, (int)cy + y, dark * 2 >= hit ? Rgb{c.r * 5 / 10, c.g * 4 / 10, c.b * 4 / 10} : c, hit * strength / 4);
        }
}
void Rule(int x, int y, int w) /* a line of ink, thinner at the ends */
{
    for (int i = 0; i < w; i++)
    {
        const int d = i < w - 1 - i ? i : w - 1 - i;
        Mix(x + i, y, kInk, d < 24 ? 40 + d * 6 : 180);
    }
}

/* ---- where everything is -------------------------------------------------- */
struct Spot { int id; Box b; };
int Spots(const PanelView &v, Spot *o)
{
    int  n = 0;
    const auto add = [&](int id, int x, int y, int w, int h) { o[n++] = {id, {x, y, w, h}}; };
    if (v.ask)
    {
        add(kYes, 54, 118, 98, 40);
        add(kNo, 168, 118, 98, 40);
        return n;
    }
    for (int i = 0; i < 4; i++) add(kTabMap + i, i * 80, kTabTop, 80, 38);
    switch (v.page)
    {
    case kPageCamera:
        for (int i = 0; i < 3; i++) add(v.frozen ? kGoOn + i : kView0 + i, 8 + i * 103, 8, 98, 34);
        add(kZoom, 4, 62, 312, 27);
        if (!v.frozen)
        {
            add(kTurn, 8, 94, 92, 30);
            add(kReset, 104, 94, 60, 30);
            add(kFreeze, 168, 94, 72, 30);
        }
        add(kHeight, 248, 94, 64, 102);
        add(kPad, 8, 130, 232, 66);
        break;
    case kPageOptions:
        for (int row = 0; row < 6; row++)
        {
            static const int first[6] = {kWide0, kSharp0, kShadow0, kBright1, kAim0, kVoice0}, many[6] = {3, 3, 2, 4, 2, 2};
            const int w = 180 / many[row];
            for (int i = 0; i < many[row]; i++) add(first[row] + i, 130 + i * w, 8 + row * 29, w, 25);
        }
        break;
    case kPageGame:
        add(kSave, 10, 10, 300, 48);
        add(kControls, 10, 66, v.demo ? 97 : 146, 46);
        add(kReport, v.demo ? 111 : 164, 66, v.demo ? 97 : 146, 46);
        if (v.demo) add(kDemo, 212, 66, 98, 46);
        add(kSpeed, 10, 120, 97, 42);
        add(kTitle_, 111, 120, 97, 42);
        add(kQuit, 212, 120, 98, 42);
        break;
    case kPageControls:
        add(kBack, 236, 166, 76, 28);
        break;
    }
    return n;
}
Box Where(const PanelView &v, int id)
{
    Spot s[40];
    const int n = Spots(v, s);
    for (int i = 0; i < n; i++) if (s[i].id == id) return s[i].b;
    return {0, 0, 0, 0};
}

void Tabs(const PanelView &v)
{
    static const char *const kNames[4] = {"Map", "Camera", "Options", "Game"};
    const int here = v.page == kPageControls ? 3 : v.page;
    for (int x = 0; x < kW; x++) memcpy(&s_fb[x * 240], &s_paper[x * 240], (240 - kTabTop) * 2);
    Line(0, kTabTop, kW, 1, {20, 11, 9});
    Line(0, kTabTop + 1, kW, 1, {92, 64, 46}, 120);
    for (int i = 0; i < 4; i++)
    {
        const int  x = i * 80;
        const bool on = i == here && !v.ask, down = v.pressed == kTabMap + i;
        if (on)
        {
            for (int c = x + 5; c < x + 75; c++) /* paper hangs down from the page */
            {
                const int end = kTabTop + 31 + (int)(Hash(c / 3, 5) & 1);
                for (int y = kTabTop; y < end; y++) s_fb[c * 240 + 239 - y] = s_paper[c * 240 + 239 - (y - 70)];
                Mix(c, end, {0, 0, 0}, 120);
            }
            if (i == 0) Line(x + 5, kTabTop, 70, 1, kInk, 120);
            Line(x + 13, kTabTop + 26, 54, 1, kRed, 220);
        }
        else if (i > 0 && i - 1 != here) Line(x, kTabTop + 8, 1, 22, {96, 68, 50}, 130);
        Text(kTitle, x + 40, kTabTop + 4 + (down ? 1 : 0), kNames[i], on ? kRed : down ? Rgb{255, 246, 220} : Rgb{198, 176, 138}, 1);
    }
}
void Ribbon(const char *t, int y)
{
    const int w = Width(kBody, t) + 28, x = (kW - w) / 2;
    Fill(x + 2, y + 2, x + w + 2, y + 24, {0, 0, 0}, 70);
    Fill(x, y, x + w, y + 22, kWood, 244);
    Line(x, y + 1, w, 1, {150, 108, 74}, 150);
    Line(x, y + 20, w, 1, {150, 108, 74}, 150);
    Text(kBody, kW / 2, y + 1, t, kPale, 1);
}
void Finger(const PanelView &v, int from, int to) /* rows */
{
    if (!v.tap) return;
    const float r = 5.0f + v.tap * 2.0f;
    for (int y = -24; y <= 24; y++)
        for (int x = -24; x <= 24; x++)
        {
            if (v.tap_y + y < from || v.tap_y + y >= to) continue;
            const float d = sqrtf((float)(x * x + y * y)), ring = 1.6f - fabsf(d - r);
            if (ring > -1.2f && ring <= 0.4f) Mix(v.tap_x + x, v.tap_y + y, {20, 10, 8}, 150 - v.tap * 12);
            if (ring > 0) Mix(v.tap_x + x, v.tap_y + y, {255, 240, 190}, (int)(fminf(ring, 1.0f) * (262 - v.tap * 14)));
            if (d < 5) Mix(v.tap_x + x, v.tap_y + y, {255, 240, 190}, d < 4 ? 220 : 110);
        }
}
void Notes(const PanelView &v)
{
    if (v.note) Ribbon(v.note, 174);
    else if (v.say) Ribbon(v.say, 174);
}

void CameraPage(const PanelView &v)
{
    static const char *const kViews[3] = {"Original", "Behind Mio", "Her Eyes"}, *const kStill[3] = {"Go On", "Save Photo", "Start Over"};
    char t[48];
    for (int i = 0; i < 3; i++)
    {
        const int id = (v.frozen ? kGoOn : kView0) + i;
        Label(Where(v, id), v.frozen ? kStill[i] : kViews[i], !v.frozen && v.view == i, v.pressed == id);
    }
    snprintf(t, sizeof t, "Zoom %.2f\xd7", (double)v.zoom);
    Text(kBody, 12, 43, t, kInk);
    Text(kSmall, 308, 46, "or the 3D slider", kFaint, 2);
    Rule(16, 78, 288);
    for (int i = 0; i <= 8; i++) Line(24 + i * 34, i % 4 ? 75 : 72, 1, i % 4 ? 7 : 13, kInk, 120);
    Butterfly(24 + v.zoom_place * 272, 77, 12, kRed, 250);
    if (!v.frozen)
    {
        Label(Where(v, kTurn), v.view == 2 ? "Look Level" : v.view == 1 ? "Behind Her" : "Turn Back", false, v.pressed == kTurn);
        Label(Where(v, kReset), "Reset", false, v.pressed == kReset);
        Label(Where(v, kFreeze), "Freeze", false, v.pressed == kFreeze);
    }
    else
    {
        Text(kBody, 10, 92, "The game stands still.", kRed);
        Text(kSmall, 10, 111, "L goes down, R goes up. A saves, B goes on.", kInk);
    }
    const Box p = Where(v, kPad);
    Fill(p.x, p.y, p.x + p.w, p.y + p.h, kInk, 26 + (v.pressed == kPad ? 22 : 0));
    Line(p.x, p.y, p.w, 1, kInk, 190); Line(p.x, p.y + p.h - 1, p.w, 1, kInk, 190);
    Line(p.x, p.y, 1, p.h, kInk, 190); Line(p.x + p.w - 1, p.y, 1, p.h, kInk, 190);
    for (int k = 0; k < 4; k++) /* corners of a view */
    {
        const int cx = k & 1 ? p.x + p.w - 8 : p.x + 7, cy = k & 2 ? p.y + p.h - 8 : p.y + 7;
        Line(k & 1 ? cx - 8 : cx, cy, 9, 1, kRed, 190);
        Line(cx, k & 2 ? cy - 8 : cy, 1, 9, kRed, 190);
    }
    Text(kBody, p.x + p.w / 2, p.y + 16, "Drag to look around", kInk, 1);
    Text(kSmall, p.x + p.w / 2, p.y + 36, v.frozen ? "Circle Pad moves, C-stick looks" : "or use the C-stick", kFaint, 1);
    const Box h = Where(v, kHeight);
    Text(kSmall, h.x + h.w / 2, h.y - 2, "Height", kInk, 1);
    Line(h.x + h.w / 2, h.y + 18, 1, h.h - 22, kInk, 180);
    for (int i = 0; i <= 6; i++) Line(h.x + h.w / 2 - (i % 3 ? 3 : 7), h.y + 20 + i * 13, i % 3 ? 7 : 15, 1, kInk, 120);
    Butterfly(h.x + h.w / 2, h.y + 20 + (1 - v.height_place) * 78, 13, kRed, 250);
}
void OptionsPage(const PanelView &v)
{
    static const char *const kRows[6] = {"Picture", "Textures", "Shadows", "Brightness", "Tilt to aim", "Voices"};
    static const char *const kText[6][4] = {{"Auto", "800", "400"}, {"Soft", "Sharp", "Finest"}, {"Off", "On"}, {"1", "2", "3", "4"}, {"Off", "On"}, {"English", "Japanese"}};
    static const int first[6] = {kWide0, kSharp0, kShadow0, kBright1, kAim0, kVoice0}, many[6] = {3, 3, 2, 4, 2, 2};
    const int now[6] = {v.wide, v.sharp, v.shadows, v.bright - 1, v.aim, v.voices < 0 ? 0 : v.voices};
    for (int row = 0; row < 6; row++)
    {
        Text(kBody, 14, 10 + row * 29, kRows[row], kInk);
        if (row) Rule(10, 4 + row * 29 + 1, 112);
        for (int i = 0; i < many[row]; i++)
        {
            const bool off = (row == 1 && v.sharp < 0) || (row == 5 && v.voices < 0 && i == 1);
            Label(Where(v, first[row] + i), kText[row][i], now[row] == i, v.pressed == first[row] + i, kBody, off);
        }
    }
    char t[96];
    snprintf(t, sizeof t, "%d.%d pictures a second \xb7 chip %d ms \xb7 %s", v.rate10 / 10, v.rate10 % 10, v.chip,
             v.sound ? "sound on" : "no sound: dspfirm.cdc");
    if (!v.note && !v.say) Text(kSmall, kW / 2, 182, t, kFaint, 1);
}
void GamePage(const PanelView &v)
{
    Label(Where(v, kSave), "Save the Game", false, v.pressed == kSave, kTitle);
    Butterfly(40, 34, 15, kRed, v.pressed == kSave ? 0 : 230, -0.4f);
    Butterfly(280, 34, 15, kRed, v.pressed == kSave ? 0 : 230, 0.4f);
    Label(Where(v, kControls), "Controls", false, v.pressed == kControls);
    Label(Where(v, kReport), v.demo ? "Report" : "Report a Glitch", false, v.pressed == kReport);
    if (v.demo) Label(Where(v, kDemo), "Play Demo", false, v.pressed == kDemo);
    Label(Where(v, kSpeed), "Speed Test", false, v.pressed == kSpeed);
    Label(Where(v, kTitle_), "Title Screen", false, v.pressed == kTitle_);
    Label(Where(v, kQuit), "Quit", false, v.pressed == kQuit);
    if (!v.note && !v.say) Text(kSmall, kW / 2, 176, "Save before you leave.", kFaint, 1);
}
void ControlsPage(const PanelView &v)
{
    static const char *const kRows[9][2] = {{"Circle Pad", "Walk, even while aiming"}, {"Y, held", "Run"}, {"B", "Confirm, take the photo"}, {"A", "Raise or lower the camera"},
        {"X", "Menu, close the map"}, {"Select, Start", "Map, pause"}, {"L R ZL ZR", "As on the PS2"}, {"Start + Select", "Quit at once"}, {"C-Stick, finger", "Aim, or tilt"}};
    for (int i = 0; i < 9; i++)
    {
        Text(kBody, 14, 5 + i * 21, kRows[i][0], kRed);
        Text(kBody, 122, 5 + i * 21, kRows[i][1], kInk);
        if (i) Rule(10, 5 + i * 21, i < 8 ? 300 : 220);
    }
    Label(Where(v, kBack), "Back", false, v.pressed == kBack);
}
void Ask(const PanelView &v)
{
    Fill(0, 0, kW, kH, {14, 8, 7}, 150);
    for (int x = 34; x < 286; x++) memcpy(&s_fb[x * 240 + 239 - 172], &s_paper[x * 240 + 239 - 172], 130 * 2);
    Slip({34, 43, 252, 130}, false, false);
    Text(kTitle, kW / 2, 52, v.ask == 1 ? "To the title screen?" : "Leave the game?", kRed, 1);
    Text(kBody, kW / 2, 82, "What is not saved is lost.", kInk, 1);
    Label(Where(v, kYes), v.ask == 1 ? "Go" : "Leave", false, v.pressed == kYes);
    Label(Where(v, kNo), "Stay", true, v.pressed == kNo);
}
} // namespace

void PanelDraw(unsigned short *fb, const PanelView &all)
{
    s_fb = fb;
    if (!s_made) MakePaper();
    PanelView v = all;
    if (all.ask) v.ask = v.pressed = 0; /* the page behind the question */
    if (v.page == kPageMap && v.map && !all.ask) { Tabs(v); Finger(v, kTabTop, kH); return; }
    Page();
    Tabs(v);
    if (v.page == kPageCamera) CameraPage(v);
    else if (v.page == kPageOptions) OptionsPage(v);
    else if (v.page == kPageGame) GamePage(v);
    else if (v.page == kPageControls) ControlsPage(v);
    else
    {
        Butterfly(kW / 2, 74, 34, kRed, 235, 0.25f);
        Text(kTitle, kW / 2, 118, "No map of this place", kInk, 1);
        Text(kBody, kW / 2, 142, "It comes back by itself.", kFaint, 1);
    }
    if (all.ask) Ask(all);
    Notes(all);
    Finger(all, 0, kH);
}
void PanelOverMap(unsigned short *fb, const PanelView &v)
{
    s_fb = fb;
    if (!s_made) MakePaper();
    for (int i = 0; i < 3; i++) /* a frame of shadow */
    {
        Line(0, i, kW, 1, {0, 0, 0}, 130 - i * 40);
        Line(i, 0, 1, kTabTop, {0, 0, 0}, 130 - i * 40);
        Line(kW - 1 - i, 0, 1, kTabTop, {0, 0, 0}, 130 - i * 40);
        Line(0, kTabTop - 1 - i, kW, 1, {0, 0, 0}, 130 - i * 40);
    }
    char t[16];
    snprintf(t, sizeof t, "%d.%d", v.rate10 / 10, v.rate10 % 10);
    Text(kSmall, 312, 3, t, {196, 176, 140}, 2);
    Notes(v);
    Finger(v, 0, kTabTop);
}
int PanelHit(const PanelView &v, int x, int y)
{
    Spot s[40];
    const int n = Spots(v, s);
    for (int i = 0; i < n; i++)
    {
        const Box &b = s[i].b;
        if (x >= b.x - 2 && x < b.x + b.w + 2 && y >= b.y - 2 && y < b.y + b.h + 2) return s[i].id;
    }
    return kNothing;
}
void PanelMiddle(const PanelView &v, int id, int *x, int *y)
{
    const Box b = Where(v, id);
    *x = b.x + b.w / 2;
    *y = b.y + b.h / 2;
}
