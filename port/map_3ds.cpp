/* The floor map on the bottom screen: the rooms round Mio out of the game's own
 * map sheets, with doors, seals, and save points, her arrow in the middle, and
 * north up.  What to draw follows MioPan's minimap (miopan_rml_minimap.cpp,
 * d376e0d, AGPL-3.0); the drawing is ours.  The game's thread only notes what
 * is where; a thread that runs in its idle time decodes and draws. */
#include "miopan/io/miopan_fileload.h"
#include "graphics/graph2d/g2d_draw.h"
#include "graphics/graph2d/tim2.h"
#include "ingame/menu/ghost_seal_door.h"
#include "ingame/menu/menu_map.h"
#include "ingame/menu/plyr_room_info.h"
#include "ingame/menu/tim_dat/door_point_dat.h"
#include "ingame/menu/tim_dat/ghost_seal_door_dat.h"
#include "ingame/menu/tim_dat/map_room_dat.h"
#include "ingame/menu/tim_dat/map_size_dat.h"
#include "ingame/menu/tim_dat/menu_map_dat.h"
#include "ingame/menu/tim_dat/menu_map_mapdata_dat.h"
#include "ingame/menu/tim_dat/save_point_dat.h"
#include "ingame/plyr/player.h"
#include "main/gphase.h"
#include "system/eeiop/cddat.h"
#include "system/os/system.h"

#include <math.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

/* port/main_3ds.cpp */
extern "C" void PortMapSignal(void);
extern "C" void PortMapAvailable(int there);
extern "C" unsigned short *PortBottomBegin(void); /* NULL while the settings are up */
extern "C" void PortBottomEnd(void);
void VitaLog(const char *fmt, ...);

namespace
{
constexpr int   kW = 320, kH = 224;          /* the last two text rows stay text */
constexpr int   kMargin = 40;                /* paper round the sheet */
constexpr float kArrow = 0.6f, kArrowPivotX = 24.0f, kArrowPivotY = 44.0f;
constexpr int   kTexPlayer = 0x19, kTexSave = 0x1c, kTexSealMark = 0x2c;
constexpr int   kTexDoor[5] = {0x27, 0x26, 0x29, 0x2b, 0x2d};
constexpr int   kTexSealed[4] = {0x25, 0x24, 0x28, 0x2a};
constexpr int   kPaper[3] = {0x4a, 0x41, 0x30};

using Pak = std::vector<unsigned char>;
using PakRef = std::shared_ptr<const Pak>;

struct Op
{
    PakRef          pak;
    const SPRT_DAT *sprite;
    float           x, y;
    unsigned char   tint[3];
    bool            additive;
};
struct Request
{
    bool                             fresh = false; /* `ops` are new */
    std::shared_ptr<std::vector<Op>> ops;
    PakRef                           marks;
    int                              w = 0, h = 0;
    float                            x = 0, y = 0, turn = 0;
    unsigned                         serial = 0;
};
Request g_request; /* under PortMapLock */

struct { unsigned long long look; int label = -1, room = -1; std::map<int, PakRef> paks;
         float x = 1e9f, y = 0, turn = 0; } g;

/* The worker's own. */
struct { std::vector<unsigned short> sheet; int w = 0, h = 0; std::vector<unsigned char> arrow;
         int aw = 0, ah = 0; } d;

bool ReadFile(int file, Pak &data)
{
    if (file < 0 || file >= GetFileNum()) return false;
    const unsigned raw_size = GetFileSize(file);
    const bool     packed = cddatIsCmpFile(file) != 0;
    const unsigned stored = packed ? GetFileCmpSize(file) : raw_size;
    if (raw_size == 0 || stored == 0 || raw_size > 4u << 20 || stored > 4u << 20) return false;
    char raw_name[256];
    GetFileNameBuffer(file, raw_name);
    std::string name = raw_name;
    if (packed)
    {
        const auto dot = name.find_last_of('.');
        if (dot != std::string::npos) name[dot] = '_';
        name += ".cmp";
    }
    data.resize(std::max(raw_size, stored));
    MioPan_FileLoadReq req{};
    req.request_size = req.wrk_size = (int)stored;
    req.start_sector = GetFileStartSector(file);
    req.cmp_file_name = name.c_str();
    req.raw_file_name = raw_name;
    req.raw_size = raw_size;
    req.is_cmp = packed;
    req.file_no = file;
    return MioPan_FileLoadReadData(&req, data.data(), nullptr) != 0;
}

PakRef GetPak(int file)
{
    const auto known = g.paks.find(file);
    if (known != g.paks.end()) return known->second;
    auto pak = std::make_shared<Pak>();
    if (!ReadFile(file, *pak))
    {
        VitaLog("map: could not read file %d", file);
        pak->clear();
    }
    return g.paks[file] = pak;
}

int PlayerSheet()
{
    for (int i = 0; area_map_tbl[i].area_label != -1; i++)
        if (area_map_tbl[i].area_label == GetPlyrAreaNo() &&
            (GetPlyrAreaNo() < 13 || area_map_tbl[i].floor_label == GetPlyrFloor()))
            return area_map_tbl[i].map_label;
    return -1;
}
bool Seen(int room) { return room >= 0 && GetRoomInfo(room) == 1; }
bool Drawn(const ROOM_INFO_DAT &r, int label)
{
    return r.map_label == label && Seen(r.room_label) &&
           (label != 0 || MenuMapCheckHouseCondition(r.room_label) != 0);
}

void Add(std::vector<Op> &ops, const PakRef &pak, const SPRT_DAT &s, float x, float y,
         int r = 0x80, int gr = 0x80, int b = 0x80, bool additive = false)
{
    ops.push_back({pak, &s, x, y, {(unsigned char)r, (unsigned char)gr, (unsigned char)b}, additive});
}

void Rooms(std::vector<Op> &ops, const PakRef &pak, int label, int current)
{
    int group = 0;
    for (int i = 0; room_info_dat[i].map_label != -1; i++)
        if (room_info_dat[i].room_label == current) { group = room_info_dat[i].room_group_label; break; }
    for (int pass = 0; pass < 2; pass++) /* the lit ones over every other */
        for (int i = 0; room_info_dat[i].map_label != -1; i++)
        {
            const ROOM_INFO_DAT &r = room_info_dat[i];
            if (!Drawn(r, label)) continue;
            const bool lit = r.room_label == current || (group != 0 && r.room_group_label == group);
            if (lit != (pass == 1)) continue;
            const SPRT_DAT &s = menu_map_mapdata_tex[r.room_tex_label];
            lit ? Add(ops, pak, s, s.x, s.y, 0xf2, 0x96, 0x58) : Add(ops, pak, s, s.x, s.y, 0, 0, 0);
        }
}

void Doors(std::vector<Op> &ops, const PakRef &marks, int label)
{
    const MAP_DOOR_POINT *door = menu_map_door_data[label];
    if (door == nullptr) return;
    std::vector<Op> seals;
    for (; door->room_label1 != -1 || door->room_label2 != -1; door++)
    {
        const int type = door->door_type_label;
        if (type < 0 || type > 8 || (!Seen(door->room_label1) && !Seen(door->room_label2))) continue;
        const bool two = type >= 5;
        const int  shape = two ? type - 5 : type;
        const int  seal = door->ghost_seal_door_label;
        const int  state = seal != -1 ? GetGhostSealDoorState(seal) : 0;
        const bool sealed = state != 0 && state != 3 && shape < 4;
        const SPRT_DAT &leaf = menu_map_tex[sealed ? kTexSealed[shape] : kTexDoor[shape]];
        const float w = leaf.w, h = leaf.h;
        Add(ops, marks, leaf, door->x + (two && shape == 2 ? w : 0.0f), door->y, 0x80, 0x80, 0x80, true);
        if (two)
            Add(ops, marks, leaf, door->x + (shape == 0 || shape == 3 ? w : 0.0f),
                door->y + (shape != 0 ? h : 0.0f), 0x80, 0x80, 0x80, true);
        if (sealed && state == 1)
            Add(seals, marks, menu_map_tex[kTexSealMark], ghost_seal_door_data[seal].pos_x,
                ghost_seal_door_data[seal].pos_y);
    }
    ops.insert(ops.end(), seals.begin(), seals.end());
}

unsigned long long Fingerprint(int label, int room, int marks)
{
    unsigned long long hash = 1469598103934665603ull;
    auto mix = [&hash](int v) { hash ^= (unsigned)v; hash *= 1099511628211ull; };
    mix(label); mix(room); mix(marks);
    for (int i = 0; room_info_dat[i].map_label != -1; i++) mix(Seen(room_info_dat[i].room_label));
    for (int i = 0; i < GHOST_SEAL_DOOR_MAX_NUM; i++) mix(GetGhostSealDoorState(i));
    return hash;
}

/* ---- the worker -------------------------------------------------------------- */

TIM2_PICTUREHEADER *FindPicture(const Pak &pak, const SPRT_DAT &s)
{
    const unsigned char *base = pak.data();
    if (pak.size() < 0x20) return nullptr;
    const int  count = *(const int *)base;
    const int *offsets = (const int *)(base + 0x10);
    const auto tbp = [](u_long t) { return (unsigned)(t & 0x3fff); };
    const auto cbp = [](u_long t) { return (unsigned)(t >> 37 & 0x3fff); };
    for (int i = 0; i < count && i < 256 && 0x14 + (size_t)i * 4 <= pak.size(); i++)
    {
        if (offsets[i] <= 0 || (size_t)offsets[i] + 0x100 >= pak.size()) continue;
        void *tim2 = (void *)(base + offsets[i]);
        if (memcmp(tim2, "TIM2", 4) != 0) continue;
        TIM2_PICTUREHEADER *p = Tim2GetPictureHeader(tim2, 0);
        if (p == nullptr || tbp(p->GsTex0) != tbp(s.tex0)) continue;
        if (p->ClutColors != 0 && cbp(p->GsTex0) != cbp(s.tex0)) continue;
        if (p->ImageWidth < s.u + s.w || p->ImageHeight < s.v + s.h) continue;
        return p;
    }
    return nullptr;
}

/* The sprite's texel at x, y of it: r, g, b, and 0 to 255 of opacity. */
struct Sampler
{
    TIM2_PICTUREHEADER *p;
    const SPRT_DAT     *s;
    int                 clut;
    Sampler(const Pak &pak, const SPRT_DAT &sprite)
        : p(FindPicture(pak, sprite)), s(&sprite),
          clut((sprite.tex0 >> 20 & 0x3f) == 0x14 ? (int)(sprite.tex0 >> 56 & 0x1f) : 0) {}
    void At(int x, int y, int out[4]) const
    {
        const u_int c = Tim2GetTextureColor(p, 0, clut, s->u + ((s->flip & 2) ? s->w - 1 - x : x),
                                            s->v + ((s->flip & 1) ? s->h - 1 - y : y));
        out[0] = c & 0xff; out[1] = c >> 8 & 0xff; out[2] = c >> 16 & 0xff;
        out[3] = std::min(255, (int)(c >> 24 & 0xff) * 2 * s->alpha / 0x80);
    }
};

inline unsigned short Pack(int r, int gr, int b)
{
    return (unsigned short)((r >> 3) << 11 | (gr >> 2) << 5 | b >> 3);
}
inline void Blend(unsigned short &to, const int c[4], bool additive)
{
    int o[3] = {(to >> 11) * 255 / 31, (to >> 5 & 63) * 255 / 63, (to & 31) * 255 / 31};
    for (int i = 0; i < 3; i++)
        o[i] = additive ? std::min(255, o[i] + c[i] * c[3] / 255)
                        : (c[i] * c[3] + o[i] * (255 - c[3])) / 255;
    to = Pack(o[0], o[1], o[2]);
}

/* Columns, each from its bottom up, as the 3DS's screens are laid out. */
void Build(const std::vector<Op> &ops, int w, int h)
{
    d.w = w; d.h = h;
    d.sheet.assign((size_t)w * h, Pack(kPaper[0], kPaper[1], kPaper[2]));
    for (const Op &op : ops)
    {
        const Sampler from(*op.pak, *op.sprite);
        const bool plain = from.p == nullptr; /* its picture could not be read: a block */
        const int x0 = (int)lroundf(op.x) + kMargin, y0 = (int)lroundf(op.y) + kMargin;
        for (int x = 0; x < op.sprite->w; x++)
            for (int y = 0; y < op.sprite->h; y++)
            {
                const int px = x0 + x, py = y0 + y;
                if (px < 0 || py < 0 || px >= w || py >= h) continue;
                int c[4];
                if (plain)
                {
                    const bool edge = x < 2 || y < 2 || x >= op.sprite->w - 2 || y >= op.sprite->h - 2;
                    c[0] = c[1] = c[2] = 0x80;
                    c[3] = edge ? 255 : 120;
                }
                else
                {
                    from.At(x, y, c);
                }
                if (c[3] == 0) continue;
                for (int i = 0; i < 3; i++) c[i] = std::min(255, c[i] * op.tint[i] / 0x80);
                Blend(d.sheet[(size_t)px * h + (h - 1 - py)], c, op.additive);
            }
    }
}

void BuildArrow(const Pak &marks)
{
    const SPRT_DAT &s = menu_map_tex[kTexPlayer];
    const Sampler   from(marks, s);
    if (from.p == nullptr) /* a plain arrow head */
    {
        d.aw = 48; d.ah = 88;
        d.arrow.assign(48 * 88 * 4, 0);
        for (int y = 14; y < 58; y++)
            for (int x = 24 - (y - 14) / 2; x <= 24 + (y - 14) / 2; x++)
                if (x >= 0 && x < 48) memset(&d.arrow[(size_t)(y * 48 + x) * 4], 255, 4);
        return;
    }
    d.aw = s.w; d.ah = s.h;
    d.arrow.resize((size_t)s.w * s.h * 4);
    for (int y = 0; y < s.h; y++)
        for (int x = 0; x < s.w; x++)
        {
            int c[4];
            from.At(x, y, c);
            for (int i = 0; i < 4; i++) d.arrow[((size_t)y * s.w + x) * 4 + i] = (unsigned char)c[i];
        }
}

void Paint(const Request &r)
{
    unsigned short *fb = PortBottomBegin();
    if (fb != nullptr)
    {
        /* A sheet smaller than the screen sits in its middle; else she does. */
        const auto place = [](float at, int size, int view) {
            return size <= view ? (size - view) / 2
                                : std::clamp((int)lroundf(at) - view / 2, 0, size - view);
        };
        const int left = place(r.x + kMargin, d.w, kW), top = place(r.y + kMargin, d.h, kH);
        const unsigned short paper = Pack(kPaper[0], kPaper[1], kPaper[2]);
        const int from_y = std::max(0, -top), to_y = std::min(kH, d.h - top);
        for (int x = 0; x < kW; x++)
        {
            unsigned short *column = fb + x * 240;
            const int       sx = x + left;
            if (sx < 0 || sx >= d.w || to_y <= from_y)
            {
                std::fill(column + 240 - kH, column + 240, paper);
                continue;
            }
            std::fill(column + 240 - from_y, column + 240, paper);
            std::fill(column + 240 - kH, column + 240 - to_y, paper);
            memcpy(column + 240 - to_y, &d.sheet[(size_t)sx * d.h + (d.h - (to_y + top))],
                   (size_t)(to_y - from_y) * 2);
        }
        if (!d.arrow.empty())
        {
            const float ax = r.x + kMargin - left, ay = r.y + kMargin - top;
            const float co = cosf(r.turn), si = sinf(r.turn);
            const int   reach = (int)(sqrtf((float)(d.aw * d.aw + d.ah * d.ah)) * kArrow) + 1;
            for (int y = (int)ay - reach; y <= (int)ay + reach; y++)
                for (int x = (int)ax - reach; x <= (int)ax + reach; x++)
                {
                    if (x < 0 || y < 0 || x >= kW || y >= kH) continue;
                    const float dx = x + 0.5f - ax, dy = y + 0.5f - ay;
                    const float u = (co * dx + si * dy) / kArrow + kArrowPivotX;
                    const float v = (-si * dx + co * dy) / kArrow + kArrowPivotY;
                    if (u < 0 || v < 0 || u >= d.aw || v >= d.ah) continue;
                    const unsigned char *t = &d.arrow[((size_t)(int)v * d.aw + (int)u) * 4];
                    const int c[4] = {t[0], t[1], t[2], t[3]};
                    if (c[3] != 0) Blend(fb[x * 240 + (239 - y)], c, false);
                }
        }
    }
    PortBottomEnd();
}
} // namespace

extern "C" void PortMapLock(int lock); /* port/main_3ds.cpp */

/* On the worker's thread. */
extern "C" void PortMapWork(void)
{
    PortMapLock(1);
    Request r = g_request;
    g_request.fresh = false;
    PortMapLock(0);
    if (r.ops == nullptr) return;
    if (r.fresh)
    {
        if (d.arrow.empty()) BuildArrow(*r.marks);
        Build(*r.ops, r.w, r.h);
    }
    Paint(r);
}

/* On the game's thread, once a drawn picture; `again` when the screen was wiped. */
extern "C" void PortMapTick(int again)
{
    if (!GPhaseIsActive(GID_STORY_MAIN))
    {
        PortMapAvailable(0);
        return;
    }
    if (GPhaseIsActive(GID_STORY_NORMAL))
    {
        const int label = PlayerSheet();
        if (label < 0 || label >= 17 || map_size_dat[label].w == 0)
        {
            PortMapAvailable(0);
            return;
        }
        int room = GetPlyrRoomLabel();
        if (room == -1 && label == g.label) room = g.room; /* in a doorway */
        const int marks_file = MENU_MAP_PK2 + GetLanguage();
        const unsigned long long look = Fingerprint(label, room, marks_file);
        float x = 0, y = 0;
        ChangeWorldPosToWinPos(&x, &y, label, plyr_wrk.cmn_wrk.mbox.pos, 0);
        x /= map_scall_dat[label].normal;
        y /= map_scall_dat[label].normal;
        const float turn = plyr_wrk.cmn_wrk.mbox.rot[1];
        const bool  fresh = look != g.look;
        if (fresh || again || fabsf(x - g.x) + fabsf(y - g.y) > 0.6f || fabsf(turn - g.turn) > 0.08f)
        {
            Request next;
            if (fresh)
            {
                const PakRef sheet = GetPak(map_info_dat[label].map_tex_id), marks = GetPak(marks_file);
                next.ops = std::make_shared<std::vector<Op>>();
                Rooms(*next.ops, sheet, label, room);
                for (int i = 0; map_save_point[i].map_label != -1; i++)
                    if (map_save_point[i].map_label == label && Seen(map_save_point[i].room_label))
                        Add(*next.ops, marks, menu_map_tex[kTexSave], map_save_point[i].x, map_save_point[i].y);
                Doors(*next.ops, marks, label);
                next.marks = marks;
                next.w = map_size_dat[label].w + 2 * kMargin;
                next.h = map_size_dat[label].h + 2 * kMargin;
                VitaLog("map: sheet %d, room %d, %u pieces, Mio at %d,%d", label, room,
                        (unsigned)next.ops->size(), (int)x, (int)y);
                g.look = look; g.label = label; g.room = room;
            }
            g.x = x; g.y = y; g.turn = turn;
            PortMapLock(1);
            if (fresh) { g_request = next; g_request.fresh = true; }
            g_request.x = x; g_request.y = y; g_request.turn = turn;
            PortMapLock(0);
            PortMapSignal();
        }
        PortMapAvailable(1);
        return;
    }
    if (again && g.label >= 0) PortMapSignal(); /* a menu or an event: as it was */
}

void SavePointStartReq(void); /* ingame/savepoint/savepoint.c */
extern "C" void PortSaveMenu(void) { SavePointStartReq(); }
