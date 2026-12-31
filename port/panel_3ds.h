/* The menu on the bottom screen, drawn by the processor.  It knows nothing of the
 * console or the game, so tools/panel_test draws the same pages on a PC. */
#pragma once
enum PanelPage { kPageMap, kPageCamera, kPageOptions, kPageGame, kPageControls };
/* What a finger can be on. */
enum PanelId
{
    kNothing, kTabMap, kTabCamera, kTabOptions, kTabGame,
    kView0, kView1, kView2, kZoom, kHeight, kTurn, kReset, kFreeze, kPad, kGoOn, kPhoto, kOver,
    kWide0, kWide1, kWide2, kSharp0, kSharp1, kSharp2, kShadow0, kShadow1, kBright1, kBright2, kBright3, kBright4,
    kAim0, kAim1, kVoice0, kVoice1,
    kSave, kControls, kReport, kDemo, kSpeed, kTitle_, kQuit, kYes, kNo, kBack, kPanelIds
};
struct PanelView
{
    int         page;
    int         pressed;      /* PanelId under a finger, or the demo's */
    bool        map;          /* the game has one for this place */
    bool        frozen, demo; /* the photo view; there is a demo to play */
    int         view;         /* 0 original, 1 behind, 2 eyes */
    float       zoom, zoom_place, height_place; /* places 0..1 */
    int         wide;         /* 0 auto, 1 800 columns, 2 400 */
    int         sharp;        /* 0..2, -1 no memory for it */
    int         shadows, bright, aim;
    int         voices;       /* 0 English, 1 Japanese, -1 no Japanese disc */
    int         rate10, chip, sound;
    int         ask;          /* 0, 1 to the title?, 2 quit? */
    const char *note;         /* or NULL */
    const char *say;          /* the demo's caption, or NULL */
    int         tap_x, tap_y, tap; /* the demo's finger: 0 none, else how far its ring has grown, 1..8 */
};
constexpr int kPanelMapHeight = 202; /* above the tabs */
/* fb: 320 columns of 240 dots of RGB565, each from its bottom up, as the console's. */
void PanelDraw(unsigned short *fb, const PanelView &v);      /* all of it but the map */
void PanelOverMap(unsigned short *fb, const PanelView &v);   /* what lies on the map */
int  PanelHit(const PanelView &v, int x, int y);
void PanelMiddle(const PanelView &v, int id, int *x, int *y); /* of something, for the demo */
