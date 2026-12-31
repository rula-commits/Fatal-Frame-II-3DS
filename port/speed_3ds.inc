/* The speed test, on the Game page: stand still in a slow place, tap once.  It leaves
 * out parts of the picture one by one, for three seconds each, and writes what the
 * rest cost to log.txt and speed.txt.  Any button or a finger ends it. */
extern "C" int port_skip_draw;
static const int kNow = GFX_JOIN | GFX_LIGHT;
/* free: at the rate the game chooses; else at every second step, so that all are alike. */
static const struct { int wide, fast, shadows, core, free; const char *name; } kTrials[] = {
    {1, kNow, 1, 1, 0, "everything"}, {1, kNow, 1, 0, 0, "without the fourth core"},
    {1, kNow | GFX_NO_PEOPLE | GFX_NO_ROOMS, 0, 1, 0, "no rooms, people, or shadows"}, {1, kNow, 0, 1, 0, "no shadows"},
    {0, kNow, 1, 1, 0, "everything"}, {0, kNow, 1, 0, 0, "without the fourth core"},
    {0, kNow | GFX_NO_PEOPLE | GFX_NO_ROOMS, 0, 1, 0, "no rooms, people, or shadows"}, {0, kNow, 0, 1, 0, "no shadows"},
    {1, kNow, 1, 1, 1, "everything, rate free"}, {1, kNow, 0, 1, 1, "no shadows, rate free"},
    {0, kNow, 1, 1, 1, "everything, rate free"}, {0, kNow, 1, 0, 1, "without the fourth core, rate free"}};
static const int kTrialCount = sizeof kTrials / sizeof kTrials[0];
static struct
{
    bool     on, counting;
    int      at, fast;
    u64      from;
    unsigned pictures, steps;
    float    chip, drawn, thought, worst;
    unsigned sent, tris;
    uint32_t busy, idle, shaping;
    float    result[kTrialCount], rate[kTrialCount]; /* chip time, pictures a second */
    FILE    *file;
} s_trial;

static void TrialSet(void)
{
    const auto &t = kTrials[s_trial.at];
    GfxSetWide(t.wide);
    GfxSetFast(t.fast);
    PortShadowsSet(t.shadows && s_shadows);
    ShapeCoreSetOn(t.core);
    s_trial.counting = false;
    s_trial.from = osGetTime();
    char text[64];
    snprintf(text, sizeof text, "Speed test %d of %d. It looks odd.", s_trial.at + 1, kTrialCount);
    PageNote(text);
    s_page_note_until = osGetTime() + 6000;
}
static void TrialStart(void)
{
    if (s_demo.on || s_trial.on || s_frozen) return;
    s_trial.fast = GfxFast();
    s_trial.at = 0;
    s_trial.on = true;
    s_trial.file = fopen(DATA_DIR "speed.txt", "w");
    const char *head = "speed test, test 55. Times are ms a picture; the limit for 30 pictures is 33.4";
    VitaLog("%s", head);
    if (s_trial.file) fprintf(s_trial.file, "%s\n", head);
    TrialSet();
}
static void TrialEnd(bool done)
{
    if (!s_trial.on) return;
    s_trial.on = false;
    if (s_trial.file) fclose(s_trial.file);
    s_trial.file = NULL;
    GfxSetFast(s_trial.fast);
    GfxSetWide(WideNow());
    PortShadowsSet(s_shadows);
    ShapeCoreSetOn(1);
    char text[64] = "Speed test stopped";
    if (done)
        snprintf(text, sizeof text, "%.0f pictures a second at 400. Send log.txt.", (double)s_trial.rate[10]);
    PageNote(text);
    s_page_note_until = osGetTime() + 12000;
    VitaLog("speed test: %s", done ? "done" : "stopped");
}
/* After every step; ms: the game core's work for it, without waiting for the screen. */
static void TrialStep(float ms)
{
    if (!s_trial.on || !s_trial.counting) return;
    s_trial.steps++;
    if (port_skip_draw) { s_trial.thought += ms; return; }
    s_trial.pictures++;
    s_trial.drawn += ms;
    if (ms > s_trial.worst) s_trial.worst = ms;
    s_trial.chip += GfxLastChipMs();
}
static void TrialTick(void)
{
    if (!s_trial.on) return;
    if (hidKeysDown() != 0) { TrialEnd(false); return; }
    const u64 past = osGetTime() - s_trial.from;
    if (!s_trial.counting) {
        if (past < 1000) return; /* the change is on its way through */
        s_trial.pictures = s_trial.steps = 0;
        s_trial.chip = s_trial.drawn = s_trial.thought = s_trial.worst = 0;
        s_trial.shaping = ShapeBusy();
        s_trial.sent = __atomic_load_n(&g_sent_all, __ATOMIC_RELAXED);
        s_trial.tris = __atomic_load_n(&g_tris_all, __ATOMIC_RELAXED);
        s_trial.busy = DrawCoreBusy();
        s_trial.idle = __atomic_load_n(&g_chip_idle_all, __ATOMIC_RELAXED);
        s_trial.from = osGetTime();
        s_trial.counting = true;
        return;
    }
    if (past < 3000) return;
    const auto &t = kTrials[s_trial.at];
    const float n = s_trial.pictures ? (float)s_trial.pictures : 1.0f;
    const float thought = s_trial.steps > s_trial.pictures ? s_trial.thought / (float)(s_trial.steps - s_trial.pictures) : 0.0f;
    const uint32_t busy = DrawCoreBusy() - s_trial.busy, idle = __atomic_load_n(&g_chip_idle_all, __ATOMIC_RELAXED) - s_trial.idle;
    const float core = busy > idle ? (float)((busy - idle) * 64.0 * 1000.0 / SYSCLOCK_ARM11) / n : 0.0f;
    s_trial.result[s_trial.at] = s_trial.chip / n;
    s_trial.rate[s_trial.at] = n * 1000.0f / (float)past;
    char line[240];
    snprintf(line, sizeof line, "%s, %s: chip %.1f, drawing core %.1f, fourth %.1f, game core %.1f with a picture (worst %.1f) and %.1f without, "
             "%u draws, %u triangles, %.1f pictures/s", t.wide ? "800" : "400", t.name, (double)s_trial.result[s_trial.at], (double)core,
             (double)((ShapeBusy() - s_trial.shaping) * 64.0 * 1000.0 / SYSCLOCK_ARM11 / n), (double)(s_trial.drawn / n), (double)s_trial.worst, (double)thought, (unsigned)((__atomic_load_n(&g_sent_all, __ATOMIC_RELAXED) - s_trial.sent) / n),
             (unsigned)((__atomic_load_n(&g_tris_all, __ATOMIC_RELAXED) - s_trial.tris) / n), (double)(n * 1000.0f / (float)past));
    VitaLog("speed: %s", line);
    if (s_trial.file) fprintf(s_trial.file, "%s\n", line);
    if (++s_trial.at >= kTrialCount) { TrialEnd(true); return; }
    TrialSet();
}
