// SPDX-License-Identifier: GPL-2.0-or-later
// lbppc-intel: Intel's Windows driver for Gen9 graphics (HD 530/630, UHD 620/630) can fault inside
// its shader compiler (igc64.dll, a null read) while it builds some of the game's pipelines; the
// whole game then ended. Pipeline creation on that driver runs under the loader's fault recovery
// (runtime_fault_recover, src/probe.c): a fault in the driver jumps back here and that pipeline
// stays empty, so the draws or dispatches that use it are skipped, as for a driver error.
#pragma once

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "bbport_toggles.h"
#include "video_core/renderer_vulkan/vk_instance.h"

namespace Vulkan {

/// True on drivers whose pipeline compiler is known to fault (BB_DRIVER_GUARD=0 turns it off,
/// BB_DRIVER_GUARD=1 turns it on for every driver).
inline bool DriverGuardWanted(const Instance& instance) {
    static const int forced = [] {
        const char* env = std::getenv("BB_DRIVER_GUARD");
        return env && (env[0] == '0' || env[0] == '1') ? env[0] - '0' : -1;
    }();
    if (forced >= 0) {
        return forced == 1;
    }
    return instance.GetDriverID() == vk::DriverId::eIntelProprietaryWindows;
}

/// Pipelines lost to a driver fault this run (reported in the log).
inline std::atomic<unsigned> g_driver_guard_faults{0};

/// Runs create() (a pipeline creation). Returns false if the driver faulted inside it; nothing
/// that create() made is then valid. Without the guard it simply runs create().
template <typename Create>
bool GuardedDriverCall(const Instance& instance, const char* what, const std::string& name,
                       Create&& create) {
    if (!DriverGuardWanted(instance)) {
        create();
        return true;
    }
    sigjmp_buf recover;
    sigjmp_buf* const outer = runtime_fault_recover;
    if (sigsetjmp(recover, 0)) {
        runtime_fault_recover = outer;
        const unsigned count = g_driver_guard_faults.fetch_add(1, std::memory_order_relaxed) + 1;
        std::printf("Driver guard: the graphics driver crashed building %s pipeline %s (#%u this "
                    "run); it is skipped, so something may be missing on screen\n",
                    what, name.c_str(), count);
        std::fflush(stdout);
        return false;
    }
    runtime_fault_recover = &recover;
    create();
    runtime_fault_recover = outer;
    return true;
}

} // namespace Vulkan
