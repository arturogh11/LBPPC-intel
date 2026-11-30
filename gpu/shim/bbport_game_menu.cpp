// SPDX-License-Identifier: GPL-2.0-or-later
// lbppc: the PC section of LBP3's own Settings screen (scripts/settings_menu.py adds it to the game's
// script; the game draws it like its other sections). Every text the section shows and every press
// reaches us as a LAMS.Translate key (probe.c, quit_menu_translate): the title, line n's label, a press
// of line n (which changes that setting and saves it as the in-game overlay does) and line n's
// description (the pane beside the list, while the line is under the cursor). A check box asks whether
// it is ticked through Profile.IsSectionHeadingToggled (probe.c, pc_settings_checked).
//
// The lines are fixed in the script (settings_menu.py LINES: the same order, each line's kind): change
// both together. merge M-R12: each line is a BbSettings value the in-game overlay menu and the launcher
// use too (the same lbppc.ini key), under the overlay's own name; frame generation and the frame rate
// limit are separate lines, changed through the same BbSettings calls as the overlay (SelectFrameGen,
// SetFrameRateLimit), so whatever rule those keep between the two holds here as well.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>

#include "../bbgpu.h"
#include "bbport_settings.h"

namespace {

constexpr int32_t Title = 0x4C425053;       // 'LBPS'
constexpr int32_t Label = 0x4C424C00;       // 'LBL' + line
constexpr int32_t Action = 0x4C424100;      // 'LBA' + line
constexpr int32_t Description = 0x4C424400; // 'LBD' + line; + Lines: the heading's
constexpr int32_t Checked = 0x4C424300;     // 'LBC' + line

using Values = BbSettings::Values;

// The buttons (a value that steps on each press), first in the script; the check boxes follow.
enum Button { FrameGenLine, MultiplierLine, FrameRateLine, Buttons };

// A line: its label (the overlay menu's name for it), what its description pane says, and for a check
// box the setting it shows. The buttons have no setting here: their own code below.
struct Line {
    const char* label;
    const char* description;
    std::atomic<bool> Values::*setting;
};

const Line lines[] = {
    {"Frame generation",
     "Shows a generated picture between two of the game's own: 30 frames a second look like 60, and with the "
     "frame rate at 60 they look like 120. FSR 3.1 works on any graphics card; DLSS needs a GeForce RTX 40 or 50. "
     "Adds a little input latency.",
     nullptr},
    {"Multiplier",
     "How many pictures frame generation shows for each of the game's frames. DLSS on a GeForce RTX 50 can "
     "show up to 4; FSR 3.1 and the RTX 40 show 2.",
     nullptr},
    {"Frame rate",
     "Above 30 the game draws its own extra frames: 30 (original), 60, 120, your display's rate or no limit. "
     "The game itself still runs 30 steps a second. Frame generation adds its frames on top. Changing it from 30 "
     "applies after a restart. Online games stay at 30.",
     nullptr},
    {"Fit to display refresh",
     "Never show more pictures than your display can: when the game runs faster, fewer are generated and "
     "the graphics card does less.",
     &Values::frame_gen_fit_display},
    {"FPS", "Shows the frames shown each second in the top corner of the screen.", &Values::show_fps},
    {"Frame times", "Adds the time each frame takes, in milliseconds, under the FPS counter.",
     &Values::show_frame_times},
    {"Render latency",
     "Adds the time from the game starting a frame to it reaching the screen, and the low latency mode in use "
     "(NVIDIA Reflex or AMD Anti-Lag 2, set in the launcher).",
     &Values::show_latency},
    {"VRAM", "Adds the graphics card memory in use.", &Values::show_vram},
    {"GPU usage", "Adds how busy the graphics card is.", &Values::show_gpu},
    {"CPU usage", "Adds how busy the processor is.", &Values::show_cpu},
    {"RAM usage", "Adds the system memory in use.", &Values::show_ram},
    {"Frame time graph", "Adds a graph of the last frames' times, where stutter shows as spikes.",
     &Values::show_fps_graph},
    {"Upscaler", "Adds the upscaler in use and the resolution it draws at.", &Values::show_upscaler},
    {"Mute when the game is in the background", "Silences the game while its window isn't the one in use.",
     &Values::mute_unfocused},
};
constexpr int Lines = int(sizeof(lines) / sizeof(*lines));
// merge M-R12 (design review): player-facing lines only. The counter's finer switches (colour-coded values, graph the
// game's own frames, total RAM, driver VRAM, GPU 3D engine) stay on the overlay's Counter page.
static_assert(Lines == 14, "settings_menu.py LINES has 3 buttons and 11 check boxes");
constexpr const char* SectionDescription =
    "Settings of the PC version: frame generation, the frame rate, the performance counter and sound. The "
    "launcher has the rest (resolution, display mode, low latency, upscaling).";

// The frame rate line's values in press order (frame_rate_limit, as the overlay's Frame rate page stores them).
constexpr int FrameRates[] = {BbSettings::FrameRateOriginal, 60, 120, BbSettings::FrameRateMatchDisplay,
                              BbSettings::FrameRateUnlimited};

std::mutex mutex;
std::u16string texts[2]; // what the last label and description returned (the game copies them at once)
bool logged_section = false;           // under `mutex`
int described = -1;                    // under `mutex`: the line the description pane showed last
std::atomic<bool> logged_checks{false}; // the check boxes' answer takes no lock

std::u16string Utf16(const std::string& text) {
    return std::u16string(text.begin(), text.end()); // ASCII
}

bool DlssFrameGen() {
    return BbSettings::Get().dlssg_max_multiplier > 1;
}

// Online: 30 there (FrameRateOnline reads the start environment; asked only for the frame rate line, once a frame
// while the Settings screen is open).
bool Online() {
    return BbSettings::FrameRateOnline();
}

const char* FrameGenName(int provider) {
    switch (provider) {
    case BbSettings::FrameGenOff: return "Off";
    case BbSettings::FrameGenFsr3: return "FSR 3.1";
    case BbSettings::FrameGenDlss: return "DLSS";
    default: return "AMD ML-FG"; // the launcher's experimental choices: shown, left by a press
    }
}

std::string FrameRateName(int limit) {
    switch (limit) {
    case BbSettings::FrameRateOriginal: return "30 (original)";
    case BbSettings::FrameRateMatchDisplay: return "Match display";
    case BbSettings::FrameRateUnlimited: return "Unlimited";
    default: return std::to_string(limit); // a custom limit from the overlay or lbppc.ini
    }
}

std::string LineText(int line) {
    auto& s = BbSettings::Get();
    char text[112];
    switch (line) {
    case FrameGenLine:
        std::snprintf(text, sizeof(text), "%s: %s", lines[line].label, FrameGenName(s.frame_gen));
        break;
    case MultiplierLine: {
        const bool more = s.frame_gen == BbSettings::FrameGenDlss && s.dlssg_max_multiplier > 2;
        std::snprintf(text, sizeof(text), "%s: %dx", lines[line].label,
                      s.frame_gen == BbSettings::FrameGenOff
                          ? 2 : std::min<int>(s.frame_gen_multiplier, more ? s.dlssg_max_multiplier.load() : 2));
        break;
    }
    case FrameRateLine:
        if (Online()) {
            std::snprintf(text, sizeof(text), "%s: 30 (online)", lines[line].label);
        } else {
            std::snprintf(text, sizeof(text), "%s: %s%s", lines[line].label,
                          FrameRateName(s.frame_rate_limit).c_str(),
                          BbSettings::FrameRateNeedsRestart() ? " (after a restart)" : "");
        }
        break;
    default: return lines[line].label;
    }
    return text;
}

// The value after `limit` on the frame rate line (a custom one goes to the next listed rate above it).
int NextFrameRate(int limit) {
    constexpr int count = int(sizeof(FrameRates) / sizeof(*FrameRates));
    for (int i = 0; i < count; ++i) {
        if (FrameRates[i] == limit) return FrameRates[(i + 1) % count];
    }
    return limit < 60 ? 60 : limit < 120 ? 120 : BbSettings::FrameRateMatchDisplay;
}

// A press of line `line`: the next value, saved (lbppc.ini) as the overlay saves its changes.
void Press(int line) {
    auto& s = BbSettings::Get();
    switch (line) {
    case FrameGenLine: {
        const int now = s.frame_gen;
        const int next = now == BbSettings::FrameGenOff  ? BbSettings::FrameGenFsr3
                         : now == BbSettings::FrameGenFsr3 && DlssFrameGen() ? BbSettings::FrameGenDlss
                                                                             : BbSettings::FrameGenOff;
        BbSettings::SelectFrameGen(next);
        // merge M-R11: frame generation and the extra frames run together; LBPPC_60FPS_WITH_FG=0 is their
        // never-both rule, kept here as the overlay's Frame generation row keeps it.
        if (BbSettings::NeverBoth() && next != BbSettings::FrameGenOff &&
            s.frame_rate_limit != BbSettings::FrameRateOriginal) {
            s.frame_rate_limit = BbSettings::FrameRateOriginal;
        }
        break;
    }
    case MultiplierLine: {
        if (s.frame_gen != BbSettings::FrameGenDlss || s.dlssg_max_multiplier <= 2) return; // only 2x here
        const int next = s.frame_gen_multiplier >= s.dlssg_max_multiplier ? 2 : s.frame_gen_multiplier + 1;
        s.frame_gen_multiplier = next;
        break;
    }
    case FrameRateLine:
        if (Online()) return; // 30 online (S3), as the overlay's row
        BbSettings::ForgetSlowStart(); // the player's choice wins at the next start (overlay's rule)
        BbSettings::SetFrameRateLimit(NextFrameRate(s.frame_rate_limit));
        break;
    default: {
        auto& setting = s.*lines[line].setting;
        setting = !setting;
        break;
    }
    }
    BbSettings::Save();
    const auto setting = lines[line].setting;
    std::printf("PC settings (game menu): %s%s\n", LineText(line).c_str(),
                setting ? (BbSettings::Get().*setting ? ": On" : ": Off") : "");
    std::fflush(stdout);
}

const uint16_t* Returned(int slot, std::u16string text) {
    texts[slot] = std::move(text);
    return reinterpret_cast<const uint16_t*>(texts[slot].c_str());
}

} // namespace

extern "C" const uint16_t* bbgpu_settings_menu_text(int32_t key) {
    static const char16_t title[] = u"PC", empty[] = u"";
    // Every LAMS.Translate of the game comes here first (probe.c): keys that are not ours go back without the lock.
    const bool ours = key == Title || (key >= Label && key < Label + Lines) || (key >= Action && key < Action + Lines) ||
                      (key >= Description && key <= Description + Lines);
    if (!ours) return nullptr;
    std::scoped_lock lock{mutex};
    if (key == Title) {
        // Once a session: the section is drawn, so the script edit reached the game. (The screen asks for its texts
        // when it lays itself out after a change, not every frame: openings cannot be counted from here.)
        if (!logged_section) {
            logged_section = true;
            std::printf("PC settings (game menu): section shown in the Settings screen\n");
            std::fflush(stdout);
        }
        return reinterpret_cast<const uint16_t*>(title);
    }
    if (key >= Label && key < Label + Lines) return Returned(0, Utf16(LineText(key - Label)));
    if (key >= Action && key < Action + Lines) {
        Press(key - Action);
        return reinterpret_cast<const uint16_t*>(empty);
    }
    if (key >= Description && key <= Description + Lines) {
        const int line = key - Description;
        if (line != described) { // the description pane follows the cursor: one log line per move onto ours
            described = line;
            std::printf("PC settings (game menu): cursor on %s\n", line < Lines ? lines[line].label : "the PC heading");
            std::fflush(stdout);
        }
        return Returned(1, Utf16(line < Lines ? lines[line].description : SectionDescription));
    }
    return nullptr; // not ours
}

extern "C" int bbgpu_settings_menu_checked(int32_t key) {
    if (key < Checked || key >= Checked + Lines) return -1; // not ours
    const auto setting = lines[key - Checked].setting;
    if (!logged_checks.exchange(true)) { // once a session
        std::printf("PC settings (game menu): check boxes asked (first key line %d)\n", int(key - Checked));
        std::fflush(stdout);
    }
    return setting && (BbSettings::Get().*setting).load() ? 1 : 0;
}
