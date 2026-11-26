// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <vector>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <time.h>
#ifndef _WIN32
#include <sys/resource.h>
#endif
#include "common/assert.h"
#include "bbport_settings.h"
#include "bbport_overlay.h"
#include "bbport_toggles.h"
#include "video_core/renderer_vulkan/vk_frame_capture.h"
#include "common/debug.h"
#include "common/thread.h"
#include "core/debug_state.h"
#include "core/emulator_settings.h"
#include "core/libraries/kernel/time.h"
#include "core/libraries/videoout/driver.h"
#include "core/libraries/videoout/videoout_error.h"
#include "imgui/renderer/imgui_core.h"
#include "video_core/amdgpu/liverpool.h"
#include "video_core/buffer_cache/lbppc_drawpos.h"
#include "video_core/renderer_vulkan/vk_low_latency.h"
#include "video_core/renderer_vulkan/vk_presenter.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

extern "C" void bbgpu_note_game_frame(void); // gpu/bbgpu.h

extern std::unique_ptr<Vulkan::Presenter> presenter;
extern std::unique_ptr<AmdGpu::Liverpool> liverpool;

// lbp3 (merge G2 API union): flips submitted by the guest and done, for their hang watchdog (bbgpu_flips_done).
std::atomic<unsigned long long> g_lbp3_flips_submitted{0}, g_lbp3_flips_done{0};

namespace Vulkan {
extern std::atomic<u64> g_bb_compile_ns;
extern std::atomic<u32> g_bb_compiles;
} // namespace Vulkan

namespace Libraries::VideoOut {

// lbp3 (merge G1): their timed flips (F94/F96) come with their flip plumbing (step S2); their
// rasterizer reads this flag, off here.
std::atomic<bool> g_lbp3_timed_flips{false};

constexpr static bool Is32BppPixelFormat(PixelFormat format) {
    switch (format) {
    case PixelFormat::A8R8G8B8Srgb:
    case PixelFormat::A8B8G8R8Srgb:
    case PixelFormat::A2R10G10B10:
    case PixelFormat::A2R10G10B10Srgb:
    case PixelFormat::A2R10G10B10Bt2020Pq:
        return true;
    default:
        return false;
    }
}

constexpr u32 PixelFormatBpp(PixelFormat pixel_format) {
    switch (pixel_format) {
    case PixelFormat::A16R16G16B16Float:
        return 8;
    default:
        return 4;
    }
}

VideoOutDriver::VideoOutDriver(u32 width, u32 height) {
    main_port.resolution.full_width = width;
    main_port.resolution.full_height = height;
    main_port.resolution.pane_width = width;
    main_port.resolution.pane_height = height;
    const char* separate = std::getenv("BB_PRESENT_THREAD");
    separate_swap = !(separate && separate[0] == '0');
    if (separate_swap) {
        swap_thread = std::jthread([&](std::stop_token token) { SwapThread(token); });
    }
    present_thread = std::jthread([&](std::stop_token token) { PresentThread(token); });
}

void VideoOutDriver::RunPresenter(std::function<void()> work, bool if_idle) {
    if (!separate_swap) {
        work();
        return;
    }
    {
        std::scoped_lock lock{swap_mutex};
        if (if_idle && (swap_busy || !swap_queue.empty())) {
            return; // a redraw of the last frame is pointless while frames are queued
        }
        swap_queue.push_back(std::move(work));
    }
    swap_cv.notify_one();
}

void VideoOutDriver::SwapThread(std::stop_token token) {
    Common::SetCurrentThreadName("bb:Present");
    while (true) {
        std::function<void()> work;
        {
            std::unique_lock lock{swap_mutex};
            swap_busy = false;
            if (!swap_cv.wait(lock, token, [this] { return !swap_queue.empty(); })) {
                return;
            }
            work = std::move(swap_queue.front());
            swap_queue.pop_front();
            swap_busy = true;
        }
        work();
    }
}

VideoOutDriver::~VideoOutDriver() = default;

int VideoOutDriver::Open(const ServiceThreadParams* params) {
    if (main_port.is_open) {
        return ORBIS_VIDEO_OUT_ERROR_RESOURCE_BUSY;
    }
    main_port.is_open = true;
    liverpool->SetVoPort(&main_port);
    return 1;
}

void VideoOutDriver::Close(s32 handle) {
    std::scoped_lock lock{mutex};

    // Mark as closed
    main_port.is_open = false;
    main_port.flip_rate = 0;
    main_port.prev_index = -1;

    // Clear port information
    std::memset(main_port.buffer_labels.data(), 0, sizeof(main_port.buffer_labels));
    std::memset(main_port.groups.data(), 0, sizeof(main_port.groups));
    std::memset(&main_port.vblank_status, 0, sizeof(main_port.vblank_status));
    main_port.flip_status = FlipStatus{};

    // Re-initialize buffers
    std::memset(main_port.buffer_slots.data(), 0, sizeof(main_port.buffer_slots));
    for (auto& buffer : main_port.buffer_slots) {
        buffer.group_index = -1;
    }

    // Clear events
    for (auto event : main_port.flip_events) {
        auto equeue = Kernel::GetEqueue(event);
        if (equeue != nullptr) {
            equeue->RemoveEvent(static_cast<u64>(OrbisVideoOutInternalEventId::Flip),
                                Kernel::OrbisKernelEvent::Filter::VideoOut);
        }
    }
    main_port.flip_events.clear();
    for (auto event : main_port.vblank_events) {
        auto equeue = Kernel::GetEqueue(event);
        if (equeue != nullptr) {
            equeue->RemoveEvent(static_cast<u64>(OrbisVideoOutInternalEventId::Vblank),
                                Kernel::OrbisKernelEvent::Filter::VideoOut);
        }
    }
    main_port.vblank_events.clear();
}

VideoOutPort* VideoOutDriver::GetPort(int handle) {
    if (handle != 1) [[unlikely]] {
        return nullptr;
    }
    return &main_port;
}

int VideoOutDriver::RegisterBuffers(VideoOutPort* port, s32 startIndex, void* const* addresses,
                                    s32 bufferNum, const BufferAttribute* attribute) {
    const s32 group_index = port->FindFreeGroup();
    if (group_index >= MaxDisplayBufferGroups) {
        return ORBIS_VIDEO_OUT_ERROR_NO_EMPTY_SLOT;
    }

    if (startIndex + bufferNum > MaxDisplayBuffers || startIndex > MaxDisplayBuffers ||
        bufferNum > MaxDisplayBuffers) {
        LOG_ERROR(Lib_VideoOut,
                  "Attempted to register too many buffers startIndex = {}, bufferNum = {}",
                  startIndex, bufferNum);
        return ORBIS_VIDEO_OUT_ERROR_INVALID_VALUE;
    }

    const s32 end_index = startIndex + bufferNum;
    if (bufferNum > 0 &&
        std::any_of(port->buffer_slots.begin() + startIndex, port->buffer_slots.begin() + end_index,
                    [](auto& buffer) { return buffer.group_index != -1; })) {
        return ORBIS_VIDEO_OUT_ERROR_SLOT_OCCUPIED;
    }

    if (attribute->reserved0 != 0 || attribute->reserved1 != 0) {
        LOG_ERROR(Lib_VideoOut, "Invalid reserved members");
        return ORBIS_VIDEO_OUT_ERROR_INVALID_VALUE;
    }
    if (attribute->aspect_ratio != 0) {
        LOG_ERROR(Lib_VideoOut, "Invalid aspect ratio = {}", attribute->aspect_ratio);
        return ORBIS_VIDEO_OUT_ERROR_INVALID_ASPECT_RATIO;
    }
    if (attribute->width > attribute->pitch_in_pixel) {
        LOG_ERROR(Lib_VideoOut, "Buffer width {} is larger than pitch {}", attribute->width,
                  attribute->pitch_in_pixel);
        return ORBIS_VIDEO_OUT_ERROR_INVALID_PITCH;
    }
    if (attribute->tiling_mode < TilingMode::Tile || attribute->tiling_mode > TilingMode::Linear) {
        LOG_ERROR(Lib_VideoOut, "Invalid tilingMode = {}",
                  static_cast<u32>(attribute->tiling_mode));
        return ORBIS_VIDEO_OUT_ERROR_INVALID_TILING_MODE;
    }

    LOG_INFO(Lib_VideoOut,
             "startIndex = {}, bufferNum = {}, pixelFormat = {}, aspectRatio = {}, "
             "tilingMode = {}, width = {}, height = {}, pitchInPixel = {}, option = {:#x}",
             startIndex, bufferNum, GetPixelFormatString(attribute->pixel_format),
             attribute->aspect_ratio, static_cast<u32>(attribute->tiling_mode), attribute->width,
             attribute->height, attribute->pitch_in_pixel, attribute->option);

    auto& group = port->groups[group_index];
    std::memcpy(&group.attrib, attribute, sizeof(BufferAttribute));
    group.is_occupied = true;

    for (u32 i = 0; i < bufferNum; i++) {
        const uintptr_t address = reinterpret_cast<uintptr_t>(addresses[i]);
        port->buffer_slots[startIndex + i] = VideoOutBuffer{
            .group_index = group_index,
            .address_left = address,
            .address_right = 0,
        };
        Vulkan::FrameCapture::AddDisplayBuffer(address);

        // Reset flip label also when registering buffer
        port->buffer_labels[startIndex + i] = 0;
        port->SignalVoLabel();

        presenter->RegisterVideoOutSurface(group, address);
        LOG_INFO(Lib_VideoOut, "buffers[{}] = {:#x}", i + startIndex, address);
    }

    return group_index;
}

int VideoOutDriver::UnregisterBuffers(VideoOutPort* port, s32 attributeIndex) {
    if (attributeIndex >= MaxDisplayBufferGroups || !port->groups[attributeIndex].is_occupied) {
        LOG_ERROR(Lib_VideoOut, "Invalid attribute index {}", attributeIndex);
        return ORBIS_VIDEO_OUT_ERROR_INVALID_VALUE;
    }

    auto& group = port->groups[attributeIndex];
    group.is_occupied = false;

    for (auto& buffer : port->buffer_slots) {
        if (buffer.group_index != attributeIndex) {
            continue;
        }
        buffer.group_index = -1;
    }

    return ORBIS_OK;
}

int VideoOutDriver::ChangeBufferAttribute(VideoOutPort* port, s32 attributeIndex,
                                          const BufferAttribute* attribute) {
    if (attributeIndex >= MaxDisplayBufferGroups || !port->groups[attributeIndex].is_occupied) {
        LOG_ERROR(Lib_VideoOut, "Invalid attribute index {}", attributeIndex);
        return ORBIS_VIDEO_OUT_ERROR_INVALID_VALUE;
    }

    if (attribute->reserved0 != 0 || attribute->reserved1 != 0) {
        LOG_ERROR(Lib_VideoOut, "Invalid reserved members");
        return ORBIS_VIDEO_OUT_ERROR_INVALID_VALUE;
    }
    if (attribute->aspect_ratio != 0) {
        LOG_ERROR(Lib_VideoOut, "Invalid aspect ratio = {}", attribute->aspect_ratio);
        return ORBIS_VIDEO_OUT_ERROR_INVALID_ASPECT_RATIO;
    }
    if (attribute->width > attribute->pitch_in_pixel) {
        LOG_ERROR(Lib_VideoOut, "Buffer width {} is larger than pitch {}", attribute->width,
                  attribute->pitch_in_pixel);
        return ORBIS_VIDEO_OUT_ERROR_INVALID_PITCH;
    }
    if (attribute->tiling_mode < TilingMode::Tile || attribute->tiling_mode > TilingMode::Linear) {
        LOG_ERROR(Lib_VideoOut, "Invalid tilingMode = {}",
                  static_cast<u32>(attribute->tiling_mode));
        return ORBIS_VIDEO_OUT_ERROR_INVALID_TILING_MODE;
    }

    LOG_INFO(Lib_VideoOut,
             "attributeIndex = {}, pixelFormat = {}, aspectRatio = {}, "
             "tilingMode = {}, width = {}, height = {}, pitchInPixel = {}, option = {:#x}",
             attributeIndex, GetPixelFormatString(attribute->pixel_format), attribute->aspect_ratio,
             static_cast<u32>(attribute->tiling_mode), attribute->width, attribute->height,
             attribute->pitch_in_pixel, attribute->option);

    std::unique_lock lock{port->port_mutex};
    std::memcpy(&port->groups[attributeIndex].attrib, attribute, sizeof(BufferAttribute));
    return 0;
}

void VideoOutDriver::Flip(const Request& req) {
    // Update HDR status before presenting, then present the frame (bbport: on the swap thread).
    RunPresenter([this, frame = req.frame, hdr = req.port->is_hdr] {
        if (LbppcDrawPos::Enabled()) {
            LbppcDrawPos::FlipStage(5);
        }
        presenter->SetHDR(hdr);
        presenter->Present(frame);
    });
    Vulkan::FrameCapture::OnFlip(req.index >= 0 ? req.port->buffer_slots[req.index].address_left
                                                : 0);
    BbOverlay::NoteGameFrame();
    bbgpu_note_game_frame(); // lbppc: the mouse as the touchpad moves once a game frame

    // bbport: BB_FRAME_STATS=1 prints flip rate and frame time spread every 5 seconds.
    static const bool frame_stats = EmulatorSettingsImpl::Flag("BB_FRAME_STATS", false);
    if (frame_stats) {
        using Clock = std::chrono::steady_clock;
        static Clock::time_point window_start = Clock::now(), last = window_start;
        static u32 frames;
        static double worst_ms;
        const auto now = Clock::now();
        const double frame_ms = std::chrono::duration<double, std::milli>(now - last).count();
        worst_ms = std::max(worst_ms, frame_ms);
        static std::vector<double> intervals;
        intervals.push_back(frame_ms);
        last = now;
        // Stall diagnostics: for a frame over 40 ms, what the GPU thread did and waited for
        // meanwhile. Written as one block, so lines from other threads do not land inside it.
        enum Counter : int {
            Images, ImageBytes, BufferBytes, Draws, Dispatches, Submissions, GpuUser, GpuSys,
            Idle, SyncRecording, HostCopiesWait, CopyThreadsWait, TickWait, Resident, Protect,
            ImageCreate, ImageRefresh, ReadFaults, ReadFaultNs, WriteFaultNs, Readbacks, ReadbackNs,
            SignalFaults,
            ProtectCalls, ProtectPages, RevokeCalls, RevokePages, MinorFaults, Preempted, Waits,
            NumCounters
        };
        static const std::atomic<u64>* const sources[NumCounters] = {
            &BbStats::images_registered, &BbStats::image_upload_bytes,
            &BbStats::buffer_upload_bytes, &BbStats::draws, &BbStats::dispatches,
            &BbStats::submissions, &BbStats::gpu_user_us, &BbStats::gpu_sys_us,
            &BbStats::gpu_idle_ns, &BbStats::sync_recording_ns, &BbStats::host_copies_wait_ns,
            &BbStats::copy_threads_wait_ns, &BbStats::tick_wait_ns, &BbStats::t_resident,
            &BbStats::t_protect, &BbStats::t_image_create, &BbStats::t_refresh,
            &BbStats::read_faults, &BbStats::t_read_faults, &BbStats::t_write_faults,
            &BbStats::fault_readbacks, &BbStats::t_fault_readbacks,
            &BbStats::gpu_signal_faults, &BbStats::protect_calls, &BbStats::protect_pages,
            &BbStats::protect_revoke_calls, &BbStats::protect_revoke_pages,
            &BbStats::gpu_minor_faults, &BbStats::gpu_invol_switches, &BbStats::gpu_vol_switches};
        static u64 stall_last[NumCounters], window_last[NumCounters];
        u64 counters[NumCounters];
        for (int i = 0; i < NumCounters; ++i) {
            counters[i] = sources[i]->load(std::memory_order_relaxed);
        }
        const auto since_stall = [&](Counter c) { return counters[c] - stall_last[c]; };
        const auto since_window = [&](Counter c) { return counters[c] - window_last[c]; };
        // CPU time of the GPU thread: exact on Linux; on Windows as of its last submission, in
        // scheduler ticks.
        u64 gpu_ns = (counters[GpuUser] + counters[GpuSys]) * 1000;
        if (const int clock = BbStats::gpu_thread_clock.load(); clock != -1) {
            timespec ts{};
            clock_gettime(static_cast<clockid_t>(clock), &ts);
            gpu_ns = u64(ts.tv_sec) * 1000000000ull + u64(ts.tv_nsec);
        }
        static u64 last_gpu_ns;
        static bool have_last;
        const u64 longest_protect_ns = BbStats::max_protect_ns.exchange(0, std::memory_order_relaxed);
        const u64 longest_fault_ns = BbStats::max_write_fault_ns.exchange(0, std::memory_order_relaxed);
#ifndef _WIN32 // page faults and context switches are counted on Linux only
        u64 process_faults = 0;
        if (rusage usage{}; getrusage(RUSAGE_SELF, &usage) == 0) {
            process_faults = usage.ru_minflt;
        }
        static u64 last_process_faults;
#endif
        if (frame_ms > 40.0 && have_last) {
            const auto ms = [&](Counter c) { return since_stall(c) / 1e6; };
            const auto n = [&](Counter c) { return static_cast<unsigned long long>(since_stall(c)); };
            char text[1024];
            int len = std::snprintf(
                text, sizeof(text),
                "Stall: %.1f ms frame; GPU thread on CPU %.1f ms, waited for the game %.1f, "
                "recorder %.1f, host copies %.1f, copy threads %.1f, GPU ticks %.1f ms\n"
                "       %llu draws, %llu dispatches, %llu submissions; %llu images registered, "
                "%.1f MB image uploads, %.1f MB buffer uploads\n"
                "       ms in: resident %.1f, protect %.1f, image create %.1f, image refresh %.1f, "
                "read faults %.1f (%llu), write faults %.1f, of all faults waiting for GPU "
                "readbacks %.1f (%llu)\n"
                "       protection faults %llu; protect calls %llu (%llu pages), of which "
                "write-revoking %llu (%llu pages)\n",
                frame_ms, (gpu_ns - last_gpu_ns) / 1e6, ms(Idle), ms(SyncRecording),
                ms(HostCopiesWait), ms(CopyThreadsWait), ms(TickWait), n(Draws), n(Dispatches),
                n(Submissions), n(Images), since_stall(ImageBytes) / 1e6,
                since_stall(BufferBytes) / 1e6, ms(Resident), ms(Protect), ms(ImageCreate),
                ms(ImageRefresh), ms(ReadFaultNs), n(ReadFaults), ms(WriteFaultNs), ms(ReadbackNs),
                n(Readbacks),
                n(SignalFaults), n(ProtectCalls), n(ProtectPages), n(RevokeCalls), n(RevokePages));
            if (const auto site = BbStats::TakeLongestWaitSite();
                site.file && len > 0 && len < int(sizeof(text))) {
                const char* name = site.file;
                for (const char* c = site.file; *c; ++c) {
                    if (*c == '/' || *c == '\\') {
                        name = c + 1;
                    }
                }
                len += std::snprintf(text + len, sizeof(text) - len,
                                     "       longest GPU tick wait: %s:%u, %.1f ms\n", name,
                                     site.line, site.ns / 1e6);
            }
            if (len > 0 && len < int(sizeof(text))) {
                len += std::snprintf(text + len, sizeof(text) - len,
                                     "       slowest protection change %.1f ms, slowest write fault "
                                     "%.1f ms\n",
                                     longest_protect_ns / 1e6, longest_fault_ns / 1e6);
            }
#ifndef _WIN32
            if (len > 0 && len < int(sizeof(text))) {
                len += std::snprintf(text + len, sizeof(text) - len,
                                     "       GPU thread page faults %llu (process %llu), "
                                     "%llu preempted, %llu waits\n",
                                     n(MinorFaults),
                                     static_cast<unsigned long long>(process_faults -
                                                                     last_process_faults),
                                     n(Preempted), n(Waits));
            }
#endif
            std::fputs(text, stdout);
        }
#ifndef _WIN32
        last_process_faults = process_faults;
#endif
        if (frame_ms <= 40.0) {
            BbStats::TakeLongestWaitSite(); // only waits within the stalled frame count
        }
        std::copy(std::begin(counters), std::end(counters), std::begin(stall_last));
        last_gpu_ns = gpu_ns;
        have_last = true;
        ++frames;
        const double window = std::chrono::duration<double>(now - window_start).count();
        if (window >= 5.0) {
            const u32 compiles = Vulkan::g_bb_compiles.exchange(0);
            const u64 compile_ns = Vulkan::g_bb_compile_ns.exchange(0);
            const u64 direct = Vulkan::Scheduler::direct_recordings.exchange(0);
            const u64 faults = BbStats::tracker_faults.exchange(0);
            // GPU command thread CPU time per draw: comparable between builds even when the scene
            // (and so the frame rate) differs a little.
            const u64 window_draws = since_window(Draws);
            const double us_per_draw =
                window_draws ? double(since_window(GpuUser) + since_window(GpuSys)) / window_draws
                             : 0.0;
            const double draws_per_frame = frames ? double(window_draws) / frames : 0.0;
            std::printf("Frame stats: %.1f FPS, worst frame %.1f ms (vblank %u Hz); "
                        "%u shader/pipeline compiles, %.1f ms; %llu recorder syncs; "
                        "%.0f write faults/s, %lld hot pages; GPU thread %.2f us/draw, "
                        "%.0f draws/frame, idle %.1f%%; blocked: recorder %.1f%%, host copies "
                        "%.1f%% (%.0f/frame), copy threads %.1f%%, GPU ticks %.1f%%; "
                        "reduced-size draws %.0f/frame of %.0f in the scene\n",
                        frames / window, worst_ms, EmulatorSettings.GetVblankFrequency(), compiles,
                        compile_ns / 1e6, static_cast<unsigned long long>(direct),
                        faults / window, static_cast<long long>(BbStats::hot_pages.load()),
                        us_per_draw, draws_per_frame,
                        since_window(Idle) / (window * 1e7),
                        since_window(SyncRecording) / (window * 1e7),
                        since_window(HostCopiesWait) / (window * 1e7),
                        frames ? double(BbStats::host_copy_waits.exchange(0)) / frames : 0.0,
                        since_window(CopyThreadsWait) / (window * 1e7),
                        since_window(TickWait) / (window * 1e7),
                        frames ? double(BbStats::reduced_draws.exchange(0)) / frames : 0.0,
                        frames ? double(BbStats::scene_draws.exchange(0)) / frames : 0.0);
            // Frame pacing: spread of the guest flip intervals (judder that the mean hides).
            if (intervals.size() > 2) {
                std::vector<double> sorted = intervals;
                std::sort(sorted.begin(), sorted.end());
                const double median = sorted[sorted.size() / 2];
                double sum = 0, sq = 0;
                u32 spikes = 0;
                for (const double ms : intervals) {
                    sum += ms;
                    sq += ms * ms;
                    spikes += ms > 1.5 * median;
                }
                const double mean = sum / intervals.size();
                std::printf("Frame pacing: median %.2f ms, stddev %.2f ms, min %.2f ms, p1 %.2f ms, "
                            "p99 %.2f ms, %u frames over 1.5x median\n",
                            median, std::sqrt(std::max(0.0, sq / intervals.size() - mean * mean)),
                            sorted.front(), sorted[sorted.size() / 100],
                            sorted[std::min(sorted.size() - 1, sorted.size() * 99 / 100)], spikes);
            }
            intervals.clear();
            std::copy(std::begin(counters), std::end(counters), std::begin(window_last));
            window_start = now;
            frames = 0;
            worst_ms = 0;
        }
    }

    // Update flip status.
    auto* port = req.port;
    {
        std::unique_lock lock{port->port_mutex};
        auto& flip_status = port->flip_status;
        flip_status.count++;
        g_lbp3_flips_done.fetch_add(1, std::memory_order_relaxed);
        flip_status.process_time = Libraries::Kernel::sceKernelGetProcessTime();
        flip_status.tsc = Libraries::Kernel::sceKernelReadTsc();
        flip_status.flip_arg = req.flip_arg;
        flip_status.current_buffer = req.index;
        if (req.eop) {
            --flip_status.gc_queue_num;
        }
        --flip_status.flip_pending_num;
    }

    // Trigger flip events for the port.
    for (auto event : port->flip_events) {
        auto equeue = Kernel::GetEqueue(event);
        if (equeue != nullptr) {
            equeue->TriggerEvent(
                static_cast<u64>(OrbisVideoOutInternalEventId::Flip),
                Kernel::OrbisKernelEvent::Filter::VideoOut,
                reinterpret_cast<void*>(static_cast<u64>(OrbisVideoOutInternalEventId::Flip) |
                                        (req.flip_arg << 16)));
        }
    }

    // Reset prev flip label
    if (port->prev_index != -1) {
        port->buffer_labels[port->prev_index] = 0;
        port->SignalVoLabel();
    }
    // save to prev buf index
    port->prev_index = req.index;
}

void VideoOutDriver::DrawBlankFrame() {
    RunPresenter([this] {
        const auto empty_frame = presenter->PrepareBlankFrame(true);
        presenter->Present(empty_frame, false, false);
    }, true);
}

void VideoOutDriver::DrawLastFrame() {
    RunPresenter([this] {
        const auto frame = presenter->PrepareLastFrame();
        if (frame != nullptr) {
            presenter->Present(frame, true);
        }
    }, true);
}

bool VideoOutDriver::SubmitFlip(VideoOutPort* port, s32 index, s64 flip_arg,
                                bool is_eop /*= false*/) {
    {
        std::unique_lock lock{port->port_mutex};
        if (index != -1 && port->flip_status.flip_pending_num > 16) {
            LOG_ERROR(Lib_VideoOut, "Flip queue is full");
            return false;
        }

        if (is_eop) {
            ++port->flip_status.gc_queue_num;
        }
        ++port->flip_status.flip_pending_num; // integral GPU and CPU pending flips counter
        g_lbp3_flips_submitted.fetch_add(1, std::memory_order_relaxed);
        port->flip_status.submit_tsc = Libraries::Kernel::sceKernelReadTsc();
    }

    if (!is_eop) {
        // Non EOP flips can arrive from any thread so ask GPU thread to perform them
        liverpool->SendCommand([=, this]() { SubmitFlipInternal(port, index, flip_arg, is_eop); });
    } else {
        SubmitFlipInternal(port, index, flip_arg, is_eop);
    }

    return true;
}

void VideoOutDriver::SubmitFlipInternal(VideoOutPort* port, s32 index, s64 flip_arg, bool is_eop) {
    Vulkan::Frame* frame;
    if (index == -1) {
        frame = presenter->PrepareBlankFrame(false);
    } else {
        const auto& buffer = port->buffer_slots[index];
        ASSERT_MSG(buffer.group_index >= 0, "Trying to flip an unregistered buffer!");
        const auto& group = port->groups[buffer.group_index];
        frame = presenter->PrepareFrame(group, buffer.address_left);
    }
    // bbport: the game frame this flip shows, for the latency markers (vk_low_latency.h).
    if (frame) {
        frame->latency_id = is_eop && index != -1 ? Vulkan::LowLatency::RenderSubmitEnd() : 0;
        frame->flip_time = is_eop && index != -1 ? std::chrono::steady_clock::now()
                                                 : std::chrono::steady_clock::time_point{};
    }

    {
        std::scoped_lock lock{mutex};
        requests.push({
            .frame = frame,
            .port = port,
            .flip_arg = flip_arg,
            .index = index,
            .eop = is_eop,
        });
    }
    if (is_eop && LbppcDrawPos::Enabled()) {
        LbppcDrawPos::FlipStage(3);
    }
    request_cv.notify_one();
}

void VideoOutDriver::PresentThread(std::stop_token token) {
    const std::chrono::nanoseconds vblank_period(1000000000 /
                                                 EmulatorSettings.GetVblankFrequency());

    Common::SetCurrentThreadName("shadPS4:PresentThread");
    Common::SetCurrentThreadRealtime(vblank_period);

    Common::AccurateTimer timer{vblank_period};

    // bbport: frame limit (see EmulatorSettings::GetFrameLimit). A request waits in the queue
    // until its slot. The flip times are the frame times the game sees (flip status). Slots
    // used to stay on a fixed grid that "never lags behind by more than a period": the frame
    // after a late one was flipped early, and the millisecond sleeps of Windows woke the
    // limiter up to ~1 ms late, so single intervals of 6 ms (165 FPS) passed at a cap of 120.
    // Slots are now waited for precisely (PreciseSleepUntil), and the next one is a period
    // after the slot, but no earlier than a period minus `slack` after the flip made. Counting
    // only from the flip (PR #28 as proposed) added the wake-up delay to every frame: 116 FPS
    // at a cap of 120.
    const u32 frame_limit = EmulatorSettings.GetFrameLimit();
    // bbport: frame generation with FIFO presentation lowers the limit while it runs
    // (BbSettings::frame_gen_flip_limit, set by the Presenter).
    const auto period_now = [frame_limit] {
        const int fg_limit = BbSettings::Get().frame_gen_flip_limit.load(std::memory_order_relaxed);
        // bbport: low latency keeps the limit before the game starts a frame; a finished one is
        // shown at once (vk_low_latency.h).
        if (fg_limit <= 0 && Vulkan::LowLatency::PacesFrames()) {
            return std::chrono::nanoseconds(0);
        }
        const u32 limit = fg_limit > 0 && frame_limit ? std::min(frame_limit, u32(fg_limit))
                                                      : frame_limit;
        return limit ? std::chrono::nanoseconds(1000000000 / limit) : std::chrono::nanoseconds(0);
    };
    const auto next_slot = [&](std::chrono::steady_clock::time_point slot) {
        const auto frame_period = period_now();
        const auto slack = frame_period / 16;
        return std::max(slot + frame_period,
                        std::chrono::steady_clock::now() + frame_period - slack);
    };
    auto next_flip = std::chrono::steady_clock::now();
    std::printf("VideoOut: vblank %u Hz, frame limit %u FPS\n",
                EmulatorSettings.GetVblankFrequency(), frame_limit);

    const auto receive_request = [this] -> Request {
        std::scoped_lock lk{mutex};
        if (!requests.empty()) {
            const auto request = requests.front();
            requests.pop();
            return request;
        }
        return {};
    };

    // bbport: with a frame limit (uncapped presets) a queued flip is presented as soon as it
    // arrives and its slot allows, between vblanks, instead of on the next vblank tick.
    const bool immediate_flips = frame_limit != 0;
    // lbppc (#71/#38): with a frame limit at the fast (480 Hz) vblank of the limited presets, a flip is taken as it
    // comes even when the game set a flip rate. The game sets rate 1 (every other vblank), which held each flip
    // for the next even tick, up to 4.2 ms: presents came 0.3-1.2 or 4-5 ms after the flip (37 / 29 ms pairs on
    // 1-12% of frames); now 0.26 ms (p99 0.34). The frame limit and low latency pacing keep the rate (30.0 FPS).
    // At a display-rate vblank the flip rate still counts. LBPPC_FLIP_NOW=0: as before; =1: at any vblank rate.
    static const bool flip_now = [] {
        const char* env = std::getenv("LBPPC_FLIP_NOW");
        if (env && (env[0] == '0' || env[0] == '1')) {
            return env[0] == '1';
        }
        return EmulatorSettings.GetVblankFrequency() >= 240;
    }();
    const bool take_any_tick = immediate_flips && flip_now;

    while (!token.stop_requested()) {
        timer.Start();
        const auto tick_deadline = std::chrono::steady_clock::now() + vblank_period;

        if (DebugState.IsGuestThreadsPaused()) {
            DrawLastFrame();
            timer.End();
            continue;
        }

        // Check if it's time to take a request.
        auto& vblank_status = main_port.vblank_status;
        const auto now = std::chrono::steady_clock::now();
        const bool flip_slot = !frame_limit || now >= next_flip;
        if (flip_slot && (take_any_tick || vblank_status.count % (main_port.flip_rate + 1) == 0)) {
            const auto request = receive_request();
            if (request && frame_limit) {
                next_flip = next_slot(next_flip);
            }
            if (!request) {
                if (timer.GetTotalWait().count() < 0) { // Dont draw too fast
                    if (!main_port.is_open) {
                        DrawBlankFrame();
                    } else if (ImGui::Core::MustKeepDrawing()) {
                        DrawLastFrame();
                    }
                }
            } else {
                if (request.eop && LbppcDrawPos::Enabled()) {
                    LbppcDrawPos::FlipStage(4, 0);
                }
                Flip(request);
                FRAME_END;
            }
        }

        {
            // Needs lock here as can be concurrently read by `sceVideoOutGetVblankStatus`
            std::scoped_lock lock{main_port.vo_mutex};

            // Trigger flip events for the port
            for (auto event : main_port.vblank_events) {
                auto equeue = Kernel::GetEqueue(event);
                if (equeue != nullptr) {
                    equeue->TriggerEvent(
                        static_cast<u64>(OrbisVideoOutInternalEventId::Vblank),
                        Kernel::OrbisKernelEvent::Filter::VideoOut,
                        reinterpret_cast<void*>(
                            static_cast<u64>(OrbisVideoOutInternalEventId::Vblank) |
                            (vblank_status.count << 16)));
                }
            }

            // Update vblank status
            vblank_status.count++;
            vblank_status.process_time = Libraries::Kernel::sceKernelGetProcessTime();
            vblank_status.tsc = Libraries::Kernel::sceKernelReadTsc();
            main_port.vblank_cv.notify_all();
        }

        if (!immediate_flips || (main_port.flip_rate != 0 && !take_any_tick)) {
            timer.End();
            continue;
        }
        while (!token.stop_requested()) {
            {
                std::unique_lock lk{mutex};
                if (!request_cv.wait_until(lk, tick_deadline,
                                           [&] { return !requests.empty(); })) {
                    break; // next vblank
                }
            }
            if (std::chrono::steady_clock::now() < next_flip) {
                if (next_flip >= tick_deadline) {
                    break;
                }
                Common::PreciseSleepUntil(next_flip);
            }
            const auto request = receive_request();
            if (request) {
                next_flip = next_slot(next_flip);
                if (request.eop && LbppcDrawPos::Enabled()) {
                    LbppcDrawPos::FlipStage(4, 1);
                }
                Flip(request);
                FRAME_END;
            }
        }
        std::this_thread::sleep_until(tick_deadline);
    }
}

} // namespace Libraries::VideoOut
