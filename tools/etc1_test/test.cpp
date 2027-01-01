/* Converts pictures to ETC1 and reads them back by the format's own description,
 * written apart from the converter.  Usage: test OUT [name_WxH_kK.rgba ...]
 * Without pictures it uses made-up ones, including random texels.  Writes, for each,
 * original | RGB565 as the game has it now | ETC1, side by side, to OUT/name.ppm. */
#include "../../port/etc1_3ds.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using std::vector;
static int C(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static uint32_t Texel(const uint8_t *d, int w, int x, int y)
{
    static const int T[8][4] = {{2, 8, -2, -8}, {5, 17, -5, -17}, {9, 29, -9, -29}, {13, 42, -13, -42},
                                {18, 60, -18, -60}, {24, 80, -24, -80}, {33, 106, -33, -106}, {47, 183, -47, -183}};
    const uint8_t *b = d + ((y / 8) * (w / 8) + x / 8) * 32 + ((y / 4 % 2) * 2 + x / 4 % 2) * 8;
    x %= 4; y %= 4;
    const int n = x * 4 + y, large = b[n / 8] >> (n % 8) & 1, minus = b[2 + n / 8] >> (n % 8) & 1;
    const int second = (b[4] & 1 ? y : x) >= 2;
    const int add = T[second ? b[4] >> 2 & 7 : b[4] >> 5][minus * 2 + large];
    uint32_t v = 0xff000000u;
    for (int k = 0; k < 3; k++)
    {
        const int q = b[7 - k];
        int       c;
        if (b[4] & 2)
        {
            c = q >> 3;
            if (second) c += (q & 7) >= 4 ? (q & 7) - 8 : q & 7;
            if (c < 0 || c > 31) { printf("FAULT: a colour runs over\n"); exit(1); }
            c = c * 8 + c / 4;
        }
        else c = (second ? q & 15 : q >> 4) * 17;
        v |= (uint32_t)C(c + add) << (8 * k);
    }
    return v;
}
static uint32_t As565(uint32_t p, int x, int y)
{
    static const uint8_t B[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const int d = B[y & 3][x & 3];
    uint32_t  out = 0xff000000u;
    for (int k = 0; k < 3; k++)
    {
        const int bits = k == 1 ? 6 : 5, v = p >> (8 * k) & 255, q = (v - (v >> bits) + (d >> (bits - 4))) >> (8 - bits);
        out |= (uint32_t)(bits == 6 ? q * 4 + q / 16 : q * 8 + q / 4) << (8 * k);
    }
    return out;
}
static double Away(const vector<uint32_t> &a, const vector<uint32_t> &b, int &worst)
{
    double s = 0; worst = 0;
    for (size_t i = 0; i < a.size(); i++)
        for (int k = 0; k < 3; k++)
        {
            const int d = abs((int)(a[i] >> 8 * k & 255) - (int)(b[i] >> 8 * k & 255));
            s += d * d; if (d > worst) worst = d;
        }
    return sqrt(s / (a.size() * 3));
}
int main(int n, char **v)
{
    const std::string out = n > 1 ? v[1] : ".";
    struct P { std::string name; int w, h; vector<uint32_t> t; };
    vector<P> all;
    for (int i = 2; i < n; i++)
    {
        P p; const char *s = strrchr(v[i], '/'); p.name = s ? s + 1 : v[i];
        const char *u = strchr(p.name.c_str(), '_');
        if (!u || sscanf(u, "_%dx%d", &p.w, &p.h) != 2) return 1;
        p.t.resize(p.w * p.h); FILE *f = fopen(v[i], "rb");
        if (!f || fread(p.t.data(), 4, p.t.size(), f) != p.t.size()) return 1;
        fclose(f); if (p.w >= 8 && p.h >= 8) all.push_back(p);
    }
    if (all.empty())
        for (int i = 0; i < 4; i++)
        {
            P p; p.name = i == 0 ? "random" : i == 1 ? "shade" : i == 2 ? "grain" : "black_white"; p.w = 64; p.h = 32;
            for (int y = 0; y < 32; y++) for (int x = 0; x < 64; x++)
            {
                const int g = 60 + rand() % 50, r = i == 0 ? rand() & 0xffffff : i == 1 ? (x * 2 + y) * 0x010101 :
                              i == 2 ? g | (g * 3 / 4) << 8 | (g / 2) << 16 : rand() & 1 ? 0xffffff : 0;
                p.t.push_back(0xff000000u | r);
            }
            all.push_back(p);
        }
    size_t blocks = 0; double quick = 0, slow = 0; int kept = 0;
    for (const P &p : all)
    {
        vector<uint8_t> d(Etc1Bytes(p.w, p.h)), q(d.size());
        Etc1Loss        loss = {}, lq = {};
        auto a = std::chrono::steady_clock::now(); Etc1Encode(q.data(), p.t.data(), p.w, p.h, 0, &lq);
        auto b = std::chrono::steady_clock::now(); Etc1Encode(d.data(), p.t.data(), p.w, p.h, 2, &loss);
        auto c = std::chrono::steady_clock::now();
        quick += std::chrono::duration<double>(b - a).count(); slow += std::chrono::duration<double>(c - b).count();
        blocks += p.w * p.h / 16;
        vector<uint32_t> e(p.t.size()), g(p.t.size()), h(p.t.size());
        for (int y = 0; y < p.h; y++) for (int x = 0; x < p.w; x++)
        {
            e[y * p.w + x] = Texel(d.data(), p.w, x, y); h[y * p.w + x] = Texel(q.data(), p.w, x, y);
            g[y * p.w + x] = As565(p.t[y * p.w + x], x, y);
        }
        int w1, w2, w3; const double r1 = Away(p.t, g, w1), r2 = Away(p.t, e, w2), r3 = Away(p.t, h, w3);
        if (fabs(sqrt((double)loss.square / (loss.texels * 3)) - r2) > 0.01) { printf("FAULT: the two readers differ\n"); return 1; }
        const bool good = Etc1Good(loss); kept += good;
        printf("%-28s 565 %4.1f (%3d)  ETC1 %4.1f (%3d)  quick %4.1f  tint %4.1f%% soft %3.0f%% bad %3.0f%%  %s\n", p.name.c_str(), r1, w1, r2, w2, r3,
               100.0 * loss.tint / loss.blocks, 100.0 * loss.soft / loss.blocks, loss.soft ? 100.0 * loss.soft_bad / loss.soft : 0, good ? "ETC1" : "stays");
        FILE *f = fopen((out + "/" + p.name + ".ppm").c_str(), "wb"); if (!f) continue;
        fprintf(f, "P6 %d %d 255\n", p.w * 3, p.h);
        for (int y = 0; y < p.h; y++) for (int i = 0; i < 3; i++) for (int x = 0; x < p.w; x++)
            fwrite(&(i == 0 ? p.t : i == 1 ? g : e)[y * p.w + x], 1, 3, f);
        fclose(f);
    }
    printf("%zu pictures, %d as ETC1; %.2f us a block quick, %.2f with more tries\n", all.size(), kept, quick * 1e6 / blocks, slow * 1e6 / blocks);
}
