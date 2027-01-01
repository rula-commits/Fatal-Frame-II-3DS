/* ETC1 for the 3DS's chip.  A block of 4x4 texels is two halves, side by side or one
 * over the other.  Each half has one colour and one pair of steps; each texel adds or
 * takes off one of the two, the same for red, green and blue.  So brightness is kept
 * well, and a half with two hues is not.
 *
 * A step is the same for all three colours, so for a texel that is d away from the
 * base (the three differences added up) a step m leaves 3mm - 2md more error.  The best
 * step follows from d alone, without trying each on every colour. */
#include "etc1_3ds.h"
#include <stddef.h>
#include <string.h>

namespace
{
const int kStep[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}};
/* Texel numbers go down the columns.  [top and bottom?][which half][eight of them] */
const uint8_t kHalf[2][2][8] = {{{0, 1, 2, 3, 4, 5, 6, 7}, {8, 9, 10, 11, 12, 13, 14, 15}},
                                {{0, 1, 4, 5, 8, 9, 12, 13}, {2, 3, 6, 7, 10, 11, 14, 15}}};

inline int Clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
inline int Wide5(int v) { return (v << 3) | (v >> 2); }
inline int Wide4(int v) { return v * 17; }
inline int Square(int v) { return v * v; }

struct Fit
{
    int table, error;
};

/* The best steps for eight texels round a base colour. */
Fit FitSteps(const int (*c)[3], const uint8_t *which, const int *base, int limit)
{
    int away[8], fixed = 0, sr = 0, sg = 0, sb = 0;
    for (int i = 0; i < 8; i++)
    {
        const int *p = c[which[i]], r = p[0] - base[0], g = p[1] - base[1], b = p[2] - base[2];
        const int d = r + g + b;
        fixed += r * r + g * g + b * b;
        sr += r;
        sg += g;
        sb += b;
        away[i] = d < 0 ? -d : d;
    }
    /* No step can mend a wrong hue, and the eye sees a tinted block before a dull one:
     * the hue's share of the error counts three times more. */
    fixed += (Square(sr - sg) + Square(sg - sb) + Square(sb - sr)) / 8;
    Fit best = {0, limit};
    int before = 0x7fffffff;
    for (int t = 0; t < 8; t++)
    {
        const int small = kStep[t][0], large = kStep[t][1], turn = 3 * (small + large);
        int       e = fixed;
        for (int i = 0; i < 8; i++)
        {
            const int m = 2 * away[i] > turn ? large : small;
            e += m * (3 * m - 2 * away[i]);
        }
        if (e < best.error) best = {t, e};
        if (e > before) break; /* the steps only get larger */
        before = e;
    }
    return best;
}

struct Side
{
    int q[3], base[3]; /* the colour as stored, and as the chip widens it */
    Fit fit;
};

/* Neighbours of a base colour: all three up or down (the steps cover most of that),
 * then each alone. */
void Nudge(const int (*c)[3], const uint8_t *which, bool five, Side &s)
{
    const int top = five ? 31 : 15;
    for (int k = 0; k < 6; k++)
    {
        Side n = s;
        int &v = n.q[k >> 1];
        v += k & 1 ? 1 : -1;
        if (v < 0 || v > top) continue;
        n.base[k >> 1] = five ? Wide5(v) : Wide4(v);
        n.fit = FitSteps(c, which, n.base, s.fit.error);
        if (n.fit.error < s.fit.error) s = n;
    }
}

uint64_t Block(const int (*c)[3], int tries)
{
    Side best[2];
    int  error = 0x7fffffff, way = 0;
    bool near = false;
    for (int flip = 0; flip < 2; flip++)
    {
        int sum[2][3] = {};
        for (int h = 0; h < 2; h++)
            for (int i = 0; i < 8; i++)
                for (int k = 0; k < 3; k++) sum[h][k] += c[kHalf[flip][h][i]][k];
        /* Both ways of keeping the two colours: five bits and a small change, or four
         * bits each.  The first is finer, the second can hold two that differ. */
        for (int fine = 1; fine >= 0; fine--)
        {
            Side s[2];
            bool cut = false;
            for (int k = 0; k < 3; k++)
            {
                const int top = fine ? 31 : 15;
                int       q = (sum[0][k] * top + 1020) / 2040, p = (sum[1][k] * top + 1020) / 2040;
                if (fine && p - q > 3) { p = q + 3; cut = true; }
                if (fine && p - q < -4) { p = q - 4; cut = true; }
                s[0].q[k] = q;
                s[1].q[k] = p;
            }
            for (int h = 0; h < 2; h++)
            {
                for (int k = 0; k < 3; k++) s[h].base[k] = fine ? Wide5(s[h].q[k]) : Wide4(s[h].q[k]);
                s[h].fit = FitSteps(c, kHalf[flip][h], s[h].base, 0x7fffffff);
            }
            for (int t = 0; t < tries; t++)
            {
                Side n[2] = {s[0], s[1]};
                Nudge(c, kHalf[flip][0], fine, n[0]);
                Nudge(c, kHalf[flip][1], fine, n[1]);
                bool ok = true;
                for (int k = 0; fine && k < 3; k++)
                {
                    const int d = n[1].q[k] - n[0].q[k];
                    if (d < -4 || d > 3) ok = false;
                }
                if (!ok) break;
                s[0] = n[0];
                s[1] = n[1];
            }
            const int e = s[0].fit.error + s[1].fit.error;
            if (e < error)
            {
                error = e;
                way = flip;
                near = fine;
                best[0] = s[0];
                best[1] = s[1];
            }
            if (fine && !cut) break; /* four bits would only be coarser */
        }
    }
    uint64_t v = 0;
    for (int k = 0; k < 3; k++)
    {
        const int a = best[0].q[k], b = best[1].q[k];
        v |= (uint64_t)(near ? (a << 3) | ((b - a) & 7) : (a << 4) | b) << (56 - 8 * k);
    }
    v |= (uint64_t)best[0].fit.table << 37 | (uint64_t)best[1].fit.table << 34;
    v |= (uint64_t)near << 33 | (uint64_t)way << 32;
    for (int h = 0; h < 2; h++)
    {
        const Side &s = best[h];
        for (int i = 0; i < 8; i++)
        {
            /* This time as the chip does it, cut off at black and white. */
            const int at = kHalf[way][h][i], *p = c[at];
            int       least = 0x7fffffff, pick = 0;
            for (int k = 0; k < 4; k++)
            {
                const int m = k & 2 ? -kStep[s.fit.table][k & 1] : kStep[s.fit.table][k & 1];
                const int e = Square(Clamp(s.base[0] + m) - p[0]) + Square(Clamp(s.base[1] + m) - p[1]) +
                              Square(Clamp(s.base[2] + m) - p[2]);
                if (e < least)
                {
                    least = e;
                    pick = k;
                }
            }
            v |= (uint64_t)(pick & 1) << at | (uint64_t)(pick >> 1) << (at + 16);
        }
    }
    return v;
}

void Measure(const int (*c)[3], uint64_t v, Etc1Loss &loss)
{
    const bool near = v >> 33 & 1;
    const int  way = (int)(v >> 32 & 1);
    int        low[3] = {255, 255, 255}, high[3] = {}, low2[3] = {255, 255, 255}, high2[3] = {}, sum[3] = {};
    for (int h = 0; h < 2; h++)
    {
        int base[3];
        for (int k = 0; k < 3; k++)
        {
            const int b = (int)(v >> (56 - 8 * k) & 255);
            if (near)
                base[k] = Wide5((b >> 3) + (h ? ((b & 7) ^ 4) - 4 : 0));
            else
                base[k] = Wide4(h ? b & 15 : b >> 4);
        }
        const int table = (int)(v >> (h ? 34 : 37) & 7);
        for (int i = 0; i < 8; i++)
        {
            const int at = kHalf[way][h][i];
            int       m = kStep[table][v >> at & 1];
            if (v >> (at + 16) & 1) m = -m;
            for (int k = 0; k < 3; k++)
            {
                const int was = c[at][k], is = Clamp(base[k] + m);
                loss.square += (uint32_t)Square(is - was);
                sum[k] += is - was;
                if (was < low[k]) low[k] = was;
                if (was > high[k]) high[k] = was;
                if (is < low2[k]) low2[k] = is;
                if (is > high2[k]) high2[k] = is;
            }
        }
    }
    int range = 0, range2 = 0, shift = 0;
    for (int k = 0; k < 3; k++)
    {
        if (high[k] - low[k] > range) range = high[k] - low[k];
        if (high2[k] - low2[k] > range2) range2 = high2[k] - low2[k];
        const int s = sum[k] < 0 ? -sum[k] : sum[k];
        if (s > shift) shift = s;
    }
    loss.blocks++;
    loss.texels += 16;
    if (shift > 4 * 16) loss.tint++;
    if (range <= 6)
    {
        loss.soft++;
        if (range2 > range + 6 || shift > 3 * 16) loss.soft_bad++;
    }
}
} // namespace

void Etc1Encode(uint8_t *out, const uint32_t *rgba, int w, int h, int tries, Etc1Loss *loss)
{
    for (int y = 0; y < h; y += 8)
        for (int x = 0; x < w; x += 8)
            for (int part = 0; part < 4; part++, out += 8)
            {
                const uint32_t *p = rgba + (size_t)(y + (part >> 1) * 4) * w + x + (part & 1) * 4;
                int             c[16][3];
                for (int i = 0; i < 16; i++)
                {
                    const uint32_t t = p[(i & 3) * w + (i >> 2)];
                    c[i][0] = t & 255;
                    c[i][1] = t >> 8 & 255;
                    c[i][2] = t >> 16 & 255;
                }
                const uint64_t v = Block(c, tries);
                memcpy(out, &v, 8);
                if (loss != nullptr) Measure(c, v, *loss);
            }
}

bool Etc1Good(const Etc1Loss &l)
{
    if (l.blocks == 0) return false;
    /* A mean difference of 8 levels; one block in 50 with another tint; and a picture
     * that is mostly soft shades must stay soft. */
    return l.square <= (uint64_t)l.texels * 3 * 64 && l.tint * 50 <= l.blocks &&
           (l.soft * 2 < l.blocks || l.soft_bad * 20 <= l.soft);
}
