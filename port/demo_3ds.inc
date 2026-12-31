/* The demo: with demo.txt in the fatalframe2 folder, the Game page has a button that
 * plays it.  A made-up finger works the menu, so what is shown is what a player does.
 * Each line is one thing:
 *   say TEXT          a caption; alone, none       wait SECONDS
 *   tap NAME          a name of kNames below       stick X Y SECONDS   the circle pad, -1..1
 *   zoom FROM TO SECONDS, height FROM TO SECONDS   places on the sliders, 0..1
 *   look X Y SECONDS  a drag over the pad, in dots
 * Any button or a real finger ends it.  What it changed is put back. */
static const struct { const char *name; int id; } kNames[] = {
    {"map", kTabMap}, {"camera", kTabCamera}, {"options", kTabOptions}, {"game", kTabGame},
    {"original", kView0}, {"behind", kView1}, {"eyes", kView2}, {"turn", kTurn}, {"reset", kReset},
    {"freeze", kFreeze}, {"go-on", kGoOn}, {"photo", kPhoto}, {"start-over", kOver},
    {"picture-auto", kWide0}, {"picture-800", kWide1}, {"picture-400", kWide2},
    {"textures-soft", kSharp0}, {"textures-sharp", kSharp1}, {"textures-finest", kSharp2},
    {"shadows-off", kShadow0}, {"shadows-on", kShadow1},
    {"brightness-1", kBright1}, {"brightness-2", kBright2}, {"brightness-3", kBright3}, {"brightness-4", kBright4},
    {"tilt-off", kAim0}, {"tilt-on", kAim1}, {"controls", kControls}, {"back", kBack}};
static struct
{
    bool  on, there;
    FILE *file;
    int   line;
    u64   from, until;              /* this line's time */
    int   what, id;                 /* 0 wait, 1 tap, 2 slider, 3 look, 4 stick */
    float a, b, x0, y0;
    bool  down;                     /* the made-up finger */
    int   x, y, ring;
    float stick_x, stick_y;
    char  say[64];
    int   keep[5];
    float keep_zoom, keep_height;
} s_demo;

static void DemoStart(void)
{
    s_demo.file = fopen(DATA_DIR "demo.txt", "r");
    if (!s_demo.file) return;
    s_demo.on = true;
    s_demo.line = s_demo.what = 0;
    s_demo.until = 0;
    s_demo.say[0] = 0;
    const int now[5] = {s_wide, s_sharp, s_shadows, s_bright, s_view};
    memcpy(s_demo.keep, now, sizeof now);
    s_demo.keep_zoom = s_zoom;
    s_demo.keep_height = s_height;
    VitaLog("demo: begins");
}
static void DemoEnd(const char *why)
{
    if (!s_demo.on) return;
    fclose(s_demo.file);
    s_demo.on = s_demo.down = false;
    s_demo.ring = 0;
    s_demo.say[0] = 0;
    s_demo.stick_x = s_demo.stick_y = 0;
    if (s_frozen || s_freeze) { s_kept_zoom = s_demo.keep_zoom; s_kept_height = s_demo.keep_height; s_freeze = false; }
    s_zoom = s_demo.keep_zoom;
    s_height = s_demo.keep_height;
    PanelAct(s_demo.keep[0] == 2 ? kWide0 : s_demo.keep[0] == 1 ? kWide1 : kWide2);
    if (GfxCanSharp()) PanelAct(kSharp0 + s_demo.keep[1]);
    PanelAct(kShadow0 + s_demo.keep[2]);
    PanelAct(kBright1 + s_demo.keep[3] - 1);
    if (s_view != s_demo.keep[4]) { s_view = s_demo.keep[4]; PortViewSet(s_view); }
    SaveCamera();
    s_page = kPageGame;
    VitaLog("demo: ends (%s)", why);
}
/* Once a tick, before the finger is looked at. */
static void DemoTick(void)
{
    if (!s_demo.on) return;
    if (s_demo.ring > 0 && ++s_demo.ring > 16) s_demo.ring = 0;
    if (s_quit_asked) return;
    if (hidKeysDown() & ~(KEY_TOUCH | KEY_CPAD_UP | KEY_CPAD_DOWN | KEY_CPAD_LEFT | KEY_CPAD_RIGHT | KEY_CSTICK_UP |
                          KEY_CSTICK_DOWN | KEY_CSTICK_LEFT | KEY_CSTICK_RIGHT)) { DemoEnd("a button"); return; }
    if (hidKeysDown() & KEY_TOUCH) { DemoEnd("a finger"); return; }
    const u64 now = osGetTime();
    if (now < s_demo.until) {
        const float k = (float)(now - s_demo.from) / (float)(s_demo.until - s_demo.from);
        const float e = k * k * (3 - 2 * k), at = s_demo.a + (s_demo.b - s_demo.a) * e; /* starts and stops gently */
        if (s_demo.what == 1) s_demo.down = k < 0.6f;
        else if (s_demo.what == 2 && s_demo.id == kZoom) { s_demo.down = true; s_demo.x = 24 + (int)(at * 272); }
        else if (s_demo.what == 2) { s_demo.down = true; s_demo.y = 114 + (int)((1 - at) * 78); }
        else if (s_demo.what == 3) { s_demo.down = true; s_demo.x = (int)(s_demo.x0 + s_demo.a * (k - 0.5f)); s_demo.y = (int)(s_demo.y0 + s_demo.b * (k - 0.5f)); }
        if (s_demo.down) { if (s_demo.what != 1) s_demo.ring = 4; }
        return;
    }
    if (s_demo.down) { s_demo.down = false; return; } /* the finger is lifted for a tick at least */
    s_demo.stick_x = s_demo.stick_y = 0;
    char text[96], word[20] = "", name[24] = "";
    float n[3] = {0, 0, 0};
    if (!fgets(text, sizeof text, s_demo.file)) { DemoEnd("done"); return; }
    s_demo.line++;
    text[strcspn(text, "\r\n")] = 0;
    s_demo.from = now;
    s_demo.what = 0;
    if (text[0] == '#' || sscanf(text, "%19s", word) != 1) return;
    PanelView v;
    PanelFill(&v);
    int id = 0;
    if (!strcmp(word, "say")) {
        const char *rest = text + 3;
        while (*rest == ' ') rest++;
        snprintf(s_demo.say, sizeof s_demo.say, "%.40s", rest);
    } else if (!strcmp(word, "wait") && sscanf(text, "%*s %f", n) == 1) {
        s_demo.until = now + (u64)(n[0] * 1000);
    } else if (!strcmp(word, "tap") && sscanf(text, "%*s %23s", name) == 1) {
        for (const auto &k : kNames) if (!strcmp(k.name, name)) id = k.id;
        PanelMiddle(v, id, &s_demo.x, &s_demo.y);
        if (id == 0 || (s_demo.x == 0 && s_demo.y == 0)) { VitaLog("demo: line %d: %s is not here", s_demo.line, name); return; }
        s_demo.what = 1;
        s_demo.ring = 1;
        s_demo.until = now + 450;
    } else if ((!strcmp(word, "zoom") || !strcmp(word, "height")) && sscanf(text, "%*s %f %f %f", n, n + 1, n + 2) == 3) {
        s_demo.what = 2;
        s_demo.id = word[0] == 'z' ? kZoom : kHeight;
        PanelMiddle(v, s_demo.id, &s_demo.x, &s_demo.y);
        if (s_demo.x == 0) { s_demo.what = 0; return; }
        s_demo.a = n[0]; s_demo.b = n[1];
        s_demo.until = now + (u64)(n[2] * 1000);
        if (s_demo.id == kZoom) s_demo.x = 24 + (int)(n[0] * 272); else s_demo.y = 114 + (int)((1 - n[0]) * 78);
    } else if (!strcmp(word, "look") && sscanf(text, "%*s %f %f %f", n, n + 1, n + 2) == 3) {
        s_demo.what = 3;
        PanelMiddle(v, kPad, &s_demo.x, &s_demo.y);
        if (s_demo.x == 0) { s_demo.what = 0; return; }
        s_demo.x0 = s_demo.x; s_demo.y0 = s_demo.y;
        s_demo.a = n[0]; s_demo.b = n[1];
        s_demo.x -= (int)(n[0] / 2); s_demo.y -= (int)(n[1] / 2);
        s_demo.until = now + (u64)(n[2] * 1000);
    } else if (!strcmp(word, "stick") && sscanf(text, "%*s %f %f %f", n, n + 1, n + 2) == 3) {
        s_demo.what = 4;
        s_demo.stick_x = n[0]; s_demo.stick_y = n[1];
        s_demo.until = now + (u64)(n[2] * 1000);
    } else VitaLog("demo: line %d is not understood: %s", s_demo.line, text);
}
