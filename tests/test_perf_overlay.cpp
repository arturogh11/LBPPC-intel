// lbppc (merge M-R8): LittleBigPlanet 3 PC's tests/test_perf_overlay.cpp (sethlikepie, Emre_exe), adapted to the
// merged settings (bbport_settings.cpp): the counter's overlay_scale / overlay_corner / overlay_opacity /
// overlay_layout keys with their names and meanings, clamped, written back, and LBPPC's counter as the default (top
// right, 100 %, 50 %, one item per line). Their Lbp3PerfStats::Format / CpuPercent asserts test their perf-stats
// module, which the merged tree does not have (LBPPC's counter draws its own lines); their overlay_fps .. overlay_vram
// keys are LBPPC's show_* keys here. Also the M-R8 menu keys (menu_style, Players page, switches). Synthetic data only.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include "bbport_settings.h"

static void SetEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    if (*value) setenv(name, value, 1); else unsetenv(name);
#endif
}

static std::string Read(const char* path) {
    std::ifstream in(path);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

static bool Has(const std::string& text, const std::string& line) {
    return text.find(line + "\n") != std::string::npos;
}

int main() {
    namespace S = BbSettings;
    const char* path = "perf-overlay-test.ini";
    SetEnv("BB_CONFIG", path);
    auto& v = S::Get();
    // LBPPC's counter and menu before the merge: the defaults.
    assert(v.overlay_scale == 100 && v.overlay_corner == 1 && v.overlay_opacity == 50 && v.overlay_layout == 1);
    assert(v.menu_style == S::MenuStyleLbppc && !v.discord_in_game && v.pad_background && v.keyboard_player == 1);
    assert(v.gyro_sensitivity == 1.0f && !v.record_generated && !v.effect_capture && !v.bug_report &&
           !v.report_picture && !v.save_chooser);
    for (int p = 0; p < 4; ++p) {
        assert(v.player_pad[p] == "auto");
    }

    {
        std::ofstream out(path);
        out << "show_fps=1\nshow_frame_times=1\nshow_gpu=1\nshow_cpu=1\nshow_ram=0\nshow_vram=1\n"
               "overlay_scale=400\noverlay_corner=2\noverlay_opacity=-5\noverlay_layout=0\nmenu_tab=3\n"
               "menu_style=2\ndiscord_in_game=1\nkeyboard_player=7\ngyro_sensitivity=9\n"
               "player2_pad=030000004c050000e60c000000016800|DualSense Wireless Controller|0\nplayer3_pad=none\n"
               "save_chooser=1\nlbp3_only_key=kept\n";
    }
    S::Load();
    assert(v.show_fps && v.show_frame_times && v.show_gpu && v.show_cpu && !v.show_ram && v.show_vram);
    assert(v.overlay_scale == 300 && v.overlay_corner == 2 && v.overlay_opacity == 0); // clamped, as theirs
    assert(v.overlay_layout == 0 && v.menu_tab == 3);                                  // their 0 = one line
    assert(v.menu_style == S::MenuStyleCraft && v.discord_in_game && v.keyboard_player == 4);
    assert(v.gyro_sensitivity == 4.0f && v.save_chooser);
    assert(v.player_pad[0] == "auto" && v.player_pad[2] == "none");
    assert(v.player_pad[1] == "030000004c050000e60c000000016800|DualSense Wireless Controller|0");

    v.overlay_scale = 150;
    v.overlay_opacity = 70;
    v.menu_tab = 1;
    v.player_pad[2] = "auto";
    S::Save();
    const std::string saved = Read(path);
    for (const char* line : {"show_fps=1", "show_ram=0", "overlay_scale=150", "overlay_corner=2", "overlay_opacity=70",
                             "overlay_layout=0", "menu_tab=1", "menu_style=2", "discord_in_game=1",
                             "keyboard_player=4", "gyro_sensitivity=4.00", "player3_pad=auto", "save_chooser=1",
                             "lbp3_only_key=kept"}) {
        assert(Has(saved, line));
    }
    assert(Has(saved, "player2_pad=030000004c050000e60c000000016800|DualSense Wireless Controller|0"));

    {
        std::ofstream out(path);
        out << "overlay_corner=9\nmenu_tab=-1\noverlay_scale=10\nmenu_style=-3\nplayer1_pad=\n";
    }
    S::Load();
    assert(v.overlay_corner == 3 && v.menu_tab == 0 && v.overlay_scale == 50); // LBPPC clamps the corner too
    assert(v.menu_style == S::MenuStyleLbppc && v.player_pad[0] == "auto");
    std::remove(path);
    std::printf("perf-overlay-test: pass\n");
    return 0;
}
