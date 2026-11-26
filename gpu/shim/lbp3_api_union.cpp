// SPDX-License-Identifier: GPL-2.0-or-later
// lbppc (merge step G2, API union): the functions of LittleBigPlanet 3 PC's GPU interface (gpu/lbp3gpu.h) that
// LBPPC's shim lacks, with LBPPC's behaviour until the step that owns each feature wires it:
//   controllers: gyro on unless LBPPC_MOTION_SENSORS=0, sensitivity 1, every player "auto", the keyboard is player 1,
//     input read with the window in the background (as LBPPC's runtime_pad.c), button maps from input.ini (none here);
//   hang watchdog: flip counters of videoout/driver.cpp, the GPU state report of vk_semaphore.cpp (GpuFault::HangState);
//   60 fps (S1-S3), free camera / teleport / Create mouse (X1), trophies and Discord in the game (X2), the save-list
//     chooser: inert (off, nothing drawn, no request).

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include "../lbp3gpu.h"
#include "../../src/record_pad.h"
#include "video_core/renderer_vulkan/vk_semaphore.h"

extern std::atomic<unsigned long long> g_lbp3_flips_submitted, g_lbp3_flips_done;

namespace {
std::mutex status_mutex;
std::string player_status[4]; // what each player has now (their F1 Controllers page, G2 menu)
} // namespace

extern "C" {

int lbp3gpu_choice_begin(const char*, const char* const*, const char* const*, int, int) {
    return 0;
}
int lbp3gpu_choice_poll(void) {
    return -2;
}
void lbp3gpu_trophy_notice(const char*, const char*, int) {}

int lbp3gpu_pad_background(void) {
    return 1;
}
int lbp3gpu_gyro_enabled(void) {
    static const bool on = [] {
        const char* env = std::getenv("LBPPC_MOTION_SENSORS");
        return !(env && env[0] == '0');
    }();
    return on ? 1 : 0;
}
float lbp3gpu_gyro_sensitivity(void) {
    return 1.0f;
}
int lbp3gpu_keyboard_player(void) {
    return 1;
}
int lbp3gpu_button_maps(char* pad, uint64_t pad_size, char* keys, uint64_t keys_size) {
    if (pad && pad_size) {
        pad[0] = 0;
    }
    if (keys && keys_size) {
        keys[0] = 0;
    }
    return 0;
}
int lbp3gpu_discord_enabled(void) {
    return 0;
}
int lbp3gpu_trophies_enabled(void) {
    return 0;
}
int lbp3gpu_player_pad(int, char*, uint64_t) {
    return 0; // unset: "auto"
}
void lbp3gpu_player_status(int player, const char* text) {
    if (player < 0 || player >= 4) {
        return;
    }
    std::scoped_lock lock{status_mutex};
    player_status[player] = text ? text : "";
}

uint64_t lbp3gpu_flips_done(void) {
    return g_lbp3_flips_done.load(std::memory_order_relaxed);
}
uint64_t lbp3gpu_flips_submitted(void) {
    return g_lbp3_flips_submitted.load(std::memory_order_relaxed);
}
void lbp3gpu_hang_report(FILE* out) {
    Vulkan::GpuFault::HangState(out);
}

int lbp3gpu_60fps_wanted(void) {
    return 0;
}
void lbp3gpu_60fps_status(int) {}
int lbp3gpu_last_flip(int* handle, int* index, int64_t* arg) {
    if (handle) *handle = 0;
    if (index) *index = 0;
    if (arg) *arg = 0;
    return 0;
}
void lbp3gpu_discard_next_flip(int) {}
void lbp3gpu_mark_next_flip(int) {}

// Their 60 fps file's frame-rate functions (declared there, F94 / F119; their flip plumbing is step S2): the game's 30.
void lbp3gpu_timed_flips(int) {}
void lbp3gpu_flip_target_ms(double) {}
void lbp3gpu_rate_take(double* out) {
    if (out) {
        *out = 0.0;
    }
}
double lbp3gpu_display_refresh_hz(void) {
    return 60.0;
}
int lbp3gpu_frame_rate_limit(void) {
    return 30;
}
int lbp3gpu_vsync(void) {
    return 1;
}
void lbp3gpu_frame_rate_report(double, double, int) {}

int lbp3gpu_freecam_poll(Lbp3FreecamInput* out) {
    if (out) {
        std::memset(out, 0, sizeof(*out));
    }
    return 0;
}
void lbp3gpu_freecam_info(float, float, float, float) {}
void lbp3gpu_freecam_set_active(int) {}

void lbp3gpu_teleport_report(const Lbp3TeleportReport*) {}
int lbp3gpu_teleport_take(Lbp3TeleportRequest*) {
    return 0;
}
void lbp3gpu_teleport_result(const char*) {}

int lbp3gpu_mouse_poll(Lbp3MouseInput* out) {
    if (out) {
        std::memset(out, 0, sizeof(*out));
    }
    return 0;
}
void lbp3gpu_mouse_want_relative(int) {}

// Their video recording and bug report input logs (src/record_pad.h; their lbp3_record*.cpp are not taken: E5,
// recording after the merge release): off.
int lbp3_record_inputs_wanted(void) {
    return 0;
}
int lbp3_report_inputs_wanted(void) {
    return 0;
}
void lbp3_record_pad(const Lbp3PadRecord*) {}
int lbp3_record_marker_button(void) {
    return -1;
}
int lbp3_record_marker_scancode(void) {
    return 0;
}
int lbp3_record_marker_swallow(void) {
    return 0;
}
void lbp3_record_marker(int) {}
int lbp3_record_game_state(const Lbp3GameState*) {
    return 0;
}

} // extern "C"
