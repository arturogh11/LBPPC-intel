// lbppc (merge M-R12, PR #31): the PC section of LBP3's own Settings screen (gpu/shim/bbport_game_menu.cpp), driven
// through the keys scripts/settings_menu.py makes the game ask for: every line's label, each press changes the
// BbSettings value the overlay and the launcher use and saves it to lbppc.ini under the same key, the check boxes'
// answers, the frame rate line (30 / 60 / 120 / match display / unlimited, restart note, 30 online), the
// descriptions, and keys that are not ours. Synthetic data only.
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include "../gpu/bbgpu.h"
#include "bbport_settings.h"

// lbp3_frame_rate.cpp's (it needs the presenter): counted here, the frame rate line calls it as the overlay's row does.
static int forget_slow_start = 0;
namespace BbSettings {
void ForgetSlowStart() {
    ++forget_slow_start;
}
} // namespace BbSettings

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

constexpr int32_t Title = 0x4C425053, Label = 0x4C424C00, Action = 0x4C424100, Description = 0x4C424400,
                  Checked = 0x4C424300;
constexpr int Lines = 14, Buttons = 3;

static std::string Text(int32_t key) {
    const uint16_t* t = bbgpu_settings_menu_text(key);
    assert(t);
    std::string out;
    for (; *t; ++t) out.push_back(char(*t));
    return out;
}

int main() {
    namespace S = BbSettings;
    const char* path = "game-menu-test.ini";
    SetEnv("BB_CONFIG", path);
    for (const char* name : {"LBPPC_FRAME_RATE_LIMIT", "LBPPC_TROPHIES", "BB_ONLINE", "BB_SHADNET_NPID",
                             "LBPPC_NP_USER", "LBPPC_60FPS_ONLINE", "BB_FRAME_GEN", "BB_UPSCALER"}) {
        SetEnv(name, "");
    }
    auto& v = S::Get();
    std::ofstream(path) << "# empty\n";
    S::Load();

    // Labels: the overlay's names; the buttons show their value.
    assert(Text(Title) == "PC");
    assert(Text(Label + 0) == "Frame generation: Off");
    assert(Text(Label + 1) == "Multiplier: 2x");
    assert(Text(Label + 2) == "Frame rate: 30 (original)");
    assert(Text(Label + 3) == "Fit to display refresh" && Text(Label + 4) == "FPS");
    assert(Text(Label + 13) == "Mute when the game is in the background");
    for (int n = 0; n <= Lines; ++n) {
        assert(!Text(Description + n).empty()); // each line's pane, then the heading's
    }
    assert(Text(Description + 2).find("restart") != std::string::npos &&
           Text(Description + 2).find("Online games stay at 30") != std::string::npos);
    // Not ours: the game's own lookups go on.
    for (int32_t key : {0, -912847811, Title + 1, Label + Lines, Action + Lines, Description + Lines + 1,
                        0x4C425051 /* Quit Game's */}) {
        assert(bbgpu_settings_menu_text(key) == nullptr);
    }
    assert(bbgpu_settings_menu_checked(Checked - 1) == -1 && bbgpu_settings_menu_checked(Checked + Lines) == -1);
    assert(bbgpu_settings_menu_checked(0x12345678) == -1);
    for (int n = 0; n < Buttons; ++n) {
        assert(bbgpu_settings_menu_checked(Checked + n) == 0);
    }

    // Each check box: a press flips the value, lbppc.ini gets it under the overlay's / launcher's key, the box shows it.
    struct Check {
        int line;
        const char* key;
        std::atomic<bool> S::Values::*value;
    };
    const Check checks[] = {
        {3, "frame_gen_fit_display", &S::Values::frame_gen_fit_display}, {4, "show_fps", &S::Values::show_fps},
        {5, "show_frame_times", &S::Values::show_frame_times}, {6, "show_latency", &S::Values::show_latency},
        {7, "show_vram", &S::Values::show_vram}, {8, "show_gpu", &S::Values::show_gpu},
        {9, "show_cpu", &S::Values::show_cpu}, {10, "show_ram", &S::Values::show_ram},
        {11, "show_fps_graph", &S::Values::show_fps_graph}, {12, "show_upscaling", &S::Values::show_upscaler},
        {13, "mute_unfocused", &S::Values::mute_unfocused},
    };
    static_assert(sizeof(checks) / sizeof(*checks) == Lines - Buttons);
    for (const Check& c : checks) {
        const bool before = (v.*c.value).load();
        assert(bbgpu_settings_menu_checked(Checked + c.line) == int(before));
        assert(Text(Action + c.line).empty());
        assert((v.*c.value).load() == !before);
        assert(bbgpu_settings_menu_checked(Checked + c.line) == int(!before));
        const std::string line = std::string(c.key) + "=" + (before ? "0" : "1");
        if (!Has(Read(path), line)) {
            std::printf("not saved: %s\n", line.c_str());
            return 1;
        }
        assert(Text(Action + c.line).empty()); // and back
        assert((v.*c.value).load() == before && Has(Read(path), std::string(c.key) + "=" + (before ? "1" : "0")));
    }

    // Frame generation: Off -> FSR 3.1 -> DLSS (a card with DLSS frame generation up to 4x) -> Off; the multiplier
    // steps only with DLSS above 2x.
    v.dlssg_max_multiplier = 4;
    Text(Action + 1);
    assert(v.frame_gen_multiplier == 2); // frame generation off: 2x, unchanged
    Text(Action + 0);
    assert(v.frame_gen == S::FrameGenFsr3 && Has(Read(path), "frame_gen=fsr3"));
    assert(Text(Label + 0) == "Frame generation: FSR 3.1");
    Text(Action + 0);
    assert(v.frame_gen == S::FrameGenDlss && Has(Read(path), "frame_gen=dlss"));
    Text(Action + 1);
    assert(v.frame_gen_multiplier == 3 && Has(Read(path), "frame_gen_multiplier=3") && Text(Label + 1) == "Multiplier: 3x");
    Text(Action + 1);
    Text(Action + 1);
    assert(v.frame_gen_multiplier == 2);
    Text(Action + 0);
    assert(v.frame_gen == S::FrameGenOff && Has(Read(path), "frame_gen=off"));
    v.dlssg_max_multiplier = 1; // no DLSS frame generation: FSR 3.1 -> Off
    Text(Action + 0);
    Text(Action + 0);
    assert(v.frame_gen == S::FrameGenOff);

    // Frame rate: 30 -> 60 -> 120 -> match display -> unlimited -> 30, each saved as the overlay saves it. Started at
    // 30: leaving 30 needs a restart.
    std::ofstream(path) << "frame_rate_limit=30\n";
    S::Load();
    Text(Action + 2);
    assert(v.frame_rate_limit == 60 && S::FrameRateNeedsRestart() && forget_slow_start == 1);
    assert(Text(Label + 2) == "Frame rate: 60 (after a restart)");
    assert(Has(Read(path), "frame_rate_limit=60"));
    const int after[] = {120, S::FrameRateMatchDisplay, S::FrameRateUnlimited, S::FrameRateOriginal, 60};
    const char* const shown[] = {"120", "Match display", "Unlimited", "30 (original)", "60 (after a restart)"};
    for (int i = 0; i < 5; ++i) {
        S::Load(); // the file has what the press chose (a new session started with it: live from here on)
        Text(Action + 2);
        assert(v.frame_rate_limit == after[i]);
        assert(Text(Label + 2) == std::string("Frame rate: ") + shown[i]);
    }
    S::Load();
    assert(v.frame_rate_limit == 60);
    // The whole cycle in one session: back at 30 is saved as 30 (the file kept the last other value before M-R12).
    std::ofstream(path) << "frame_rate_limit=30\n";
    S::Load();
    for (int i = 0; i < 5; ++i) {
        Text(Action + 2);
    }
    assert(v.frame_rate_limit == 30 && !S::FrameRateNeedsRestart() && Has(Read(path), "frame_rate_limit=30"));
    // A custom limit (the overlay's Custom..., or lbppc.ini): shown as is, the next press goes to the next rate above.
    std::ofstream(path) << "frame_rate_limit=72\n";
    S::Load();
    assert(Text(Label + 2) == "Frame rate: 72");
    Text(Action + 2);
    assert(v.frame_rate_limit == 120);

    // Online: 30 shown, a press changes nothing.
    SetEnv("BB_ONLINE", "1");
    assert(Text(Label + 2) == "Frame rate: 30 (online)");
    const int forgets = forget_slow_start;
    Text(Action + 2);
    assert(v.frame_rate_limit == 120 && forget_slow_start == forgets);
    SetEnv("BB_ONLINE", "");

    std::remove(path);
    std::printf("game-menu-test: all passed\n");
    return 0;
}
