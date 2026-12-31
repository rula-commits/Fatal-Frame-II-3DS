// Draws every page of the bottom screen's menu to .ppm files and checks that every button can be hit.
#include "../../port/panel_3ds.h"
#include <cstdio>
#include <string>
#include <vector>
int main(int argc, char **argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    std::vector<unsigned short> fb(320 * 240);
    PanelView v{}; v.zoom = 1; v.zoom_place = 0.21f; v.height_place = 0.39f; v.sharp = 2; v.shadows = 1; v.bright = 3; v.aim = 1; v.rate10 = 298; v.chip = 24; v.sound = 1; v.demo = true;
    int bad = 0, seen[kPanelIds] = {};
    const auto save = [&](const char *n) {
        FILE *f = fopen((dir + "/" + n + ".ppm").c_str(), "wb"); fprintf(f, "P6 320 240 255\n");
        for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) { const int p = fb[x * 240 + 239 - y]; fputc((p >> 11) * 255 / 31, f); fputc((p >> 5 & 63) * 255 / 63, f); fputc((p & 31) * 255 / 31, f); } fclose(f);
        for (int id = 1; id < kPanelIds; id++) { int x, y; PanelMiddle(v, id, &x, &y); if (!x && !y) continue; seen[id] = 1; if (PanelHit(v, x, y) != id) { printf("%s: %d is hidden\n", n, id); bad++; } } };
    const auto go = [&](const char *n) { PanelDraw(fb.data(), v); save(n); };
    v.page = kPageMap; go("nomap");
    v.page = kPageCamera; v.view = 1; go("camera"); v.frozen = true; v.pressed = kPhoto; v.note = "Saved: photos/photo_003.bmp"; go("frozen");
    v.frozen = false; v.note = nullptr; v.pressed = 0; v.page = kPageOptions; go("options");
    v.voices = -1; v.say = "Shadows on"; v.tap = 4; PanelMiddle(v, kShadow1, &v.tap_x, &v.tap_y); go("options_demo"); v.say = nullptr; v.tap = 0;
    v.page = kPageGame; go("game"); v.ask = 2; go("ask"); v.ask = 0; v.page = kPageControls; go("controls");
    v.page = kPageMap; v.map = true; for (auto &p : fb) p = 0x4a46; PanelDraw(fb.data(), v); v.note = "A ghost is near: cannot save."; PanelOverMap(fb.data(), v); save("map");
    for (int id = 1; id < kPanelIds; id++) if (!seen[id]) { printf("%d is on no page\n", id); bad++; }
    puts(bad ? "FAILED" : "passed"); return bad;
}
