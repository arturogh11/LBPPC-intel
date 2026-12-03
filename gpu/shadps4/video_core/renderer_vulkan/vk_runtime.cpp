// SPDX-FileCopyrightText: Copyright 2025 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <boost/container/small_vector.hpp>
#include "lbp3_toggles.h"
#include "video_core/buffer_cache/buffer.h"
#include "video_core/renderer_vulkan/liverpool_to_vk.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_gpu_profiler.h"
#include "video_core/renderer_vulkan/vk_scene_resolution.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/host_shaders/mask_fill_comp.h"
#include "video_core/texture_cache/blit_helper.h"
#include "video_core/host_shaders/copy_words_comp.h"
#include "video_core/host_shaders/image_to_words_comp.h"
#include "video_core/host_shaders/masked_fill_comp.h"
#include "video_core/host_shaders/fill_words_comp.h"
#include "video_core/lbppc_live.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include <vk_mem_alloc.h>
#include "video_core/texture_cache/image.h"

namespace VideoCore {
// lbppc debug (LBPPC_WATCH_DISPLAY), texture_cache.cpp.
void WatchImage(const char* what, const Image& image, u32 slice, ImageId id);
} // namespace VideoCore

#include <vulkan/vulkan_format_traits.hpp>

namespace Vulkan {

static vk::ImageType ConvertImageType(AmdGpu::ImageType type) noexcept {
    switch (type) {
    case AmdGpu::ImageType::Color1D:
    case AmdGpu::ImageType::Color1DArray:
    case AmdGpu::ImageType::Color2D:
    case AmdGpu::ImageType::Color2DMsaa:
    case AmdGpu::ImageType::Color2DArray:
    case AmdGpu::ImageType::Cube:
        return vk::ImageType::e2D;
    case AmdGpu::ImageType::Color3D:
        return vk::ImageType::e3D;
    default:
        UNREACHABLE_MSG("Unexpected image type {}", u32(type));
    }
}

static std::pair<u32, u32> SanitizeCopyLayers(const VideoCore::ImageInfo& src_info,
                                              const VideoCore::ImageInfo& dst_info,
                                              const u32 depth) {
    const auto vk_src_type = ConvertImageType(src_info.type);
    const auto vk_dst_type = ConvertImageType(dst_info.type);

    u32 src_layers = src_info.resources.layers;
    u32 dst_layers = dst_info.resources.layers;

    // 3D images can only use 1 layer.
    if (vk_src_type == vk::ImageType::e3D && src_layers != 1) {
        LOG_WARNING(Render_Vulkan, "Coercing copy 3D source layers {} to 1.", src_layers);
        src_layers = 1;
    }
    if (vk_dst_type == vk::ImageType::e3D && dst_layers != 1) {
        LOG_WARNING(Render_Vulkan, "Coercing copy 3D destination layers {} to 1.", dst_layers);
        dst_layers = 1;
    }

    // If the image type is equal, layer count must match. Take the minimum of both.
    if (vk_src_type == vk_dst_type) {
        if (src_layers != dst_layers) {
            if (src_layers > dst_layers) {
                // Source layers past the destination's capacity are dropped.
                LOG_WARNING(Render_Vulkan,
                            "Coercing copy source layers {} and destination layers {} to minimum.",
                            src_layers, dst_layers);
            } else {
                // Spare destination layers lose nothing; arrays allocated with growth headroom hit
                // this constantly.
                LOG_DEBUG(Render_Vulkan,
                          "Coercing copy source layers {} and destination layers {} to minimum.",
                          src_layers, dst_layers);
            }
            src_layers = dst_layers = std::min(src_layers, dst_layers);
        }
    } else {
        // For 2D <-> 3D copies, 2D layer count must equal 3D depth.
        if (vk_src_type == vk::ImageType::e2D && vk_dst_type == vk::ImageType::e3D &&
            src_layers != depth) {
            LOG_WARNING(Render_Vulkan,
                        "Coercing copy 2D source layers {} to 3D destination depth {}", src_layers,
                        depth);
            src_layers = depth;
        }
        if (vk_src_type == vk::ImageType::e3D && vk_dst_type == vk::ImageType::e2D &&
            dst_layers != depth) {
            LOG_WARNING(Render_Vulkan,
                        "Coercing copy 2D destination layers {} to 3D source depth {}", dst_layers,
                        depth);
            dst_layers = depth;
        }
    }

    return std::make_pair(src_layers, dst_layers);
}

/// lbp3: bytes per texel block in a buffer copy of one aspect. A depth or stencil aspect of a
/// combined format is packed on its own (D24S8 depth: 4 bytes, any stencil: 1 byte), which
/// vk::blockSize of the combined format does not give (D16S8: 3, D32S8: 5).
static u32 CopyBlockSize(const vk::Format format, const vk::ImageAspectFlags aspect) {
    if (aspect == vk::ImageAspectFlagBits::eStencil) {
        return 1;
    }
    if (aspect == vk::ImageAspectFlagBits::eDepth) {
        switch (format) {
        case vk::Format::eD16Unorm:
        case vk::Format::eD16UnormS8Uint:
            return 2;
        case vk::Format::eX8D24UnormPack32:
        case vk::Format::eD24UnormS8Uint:
        case vk::Format::eD32Sfloat:
        case vk::Format::eD32SfloatS8Uint:
            return 4;
        default:
            break;
        }
    }
    return vk::blockSize(format);
}

static u32 BufferImageCopySize(const vk::BufferImageCopy& copy, const vk::Format pixel_format) {
    const u32 row_length = copy.bufferRowLength ? copy.bufferRowLength : copy.imageExtent.width;
    const u32 height = copy.bufferImageHeight ? copy.bufferImageHeight : copy.imageExtent.height;

    const auto block = vk::blockExtent(pixel_format);
    const u32 block_size = CopyBlockSize(pixel_format, copy.imageSubresource.aspectMask);
    const u32 row_pitch = (row_length / block[0]) * block_size;
    const u32 slice_pitch = (height / block[1]) * row_pitch;

    const u32 width_in_blocks = (copy.imageExtent.width + block[0] - 1) / block[0];
    const u32 height_in_blocks = (copy.imageExtent.height + block[1] - 1) / block[1];
    const u32 num_slices = copy.imageExtent.depth * copy.imageSubresource.layerCount;

    return (num_slices - 1) * slice_pitch + (height_in_blocks - 1) * row_pitch +
           width_in_blocks * block_size;
}

Runtime::Runtime(const Instance& instance_, Scheduler& scheduler_)
    : instance{instance_}, scheduler{scheduler_}, staging_pool{instance_, scheduler_} {
    blit_helper = std::make_unique<VideoCore::BlitHelper>(instance, scheduler);

    memory_barrier.dstStageMask = vk::PipelineStageFlagBits2::eAllCommands;
    memory_barrier.dstAccessMask =
        vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite;
}

void Runtime::TickFrame() {
    staging_pool.TickFrame();
}

bool Runtime::CopyBufferCompute(const VideoCore::Buffer* src, const VideoCore::Buffer* dst,
                                std::span<const vk::BufferCopy> copies) {
    for (const auto& copy : copies) {
        if ((copy.srcOffset | copy.dstOffset | copy.size) & 3) {
            return false;
        }
    }
    const auto device = instance.GetDevice();
    if (!copy_pipeline) {
        const std::array<vk::DescriptorSetLayoutBinding, 2> bindings = {{
            {.binding = 0, .descriptorType = vk::DescriptorType::eStorageBuffer,
             .descriptorCount = 1, .stageFlags = vk::ShaderStageFlagBits::eCompute},
            {.binding = 1, .descriptorType = vk::DescriptorType::eStorageBuffer,
             .descriptorCount = 1, .stageFlags = vk::ShaderStageFlagBits::eCompute},
        }};
        copy_desc_layout = Check(device.createDescriptorSetLayoutUnique({
            .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
            .bindingCount = u32(bindings.size()),
            .pBindings = bindings.data(),
        }));
        const vk::PushConstantRange push_range{
            .stageFlags = vk::ShaderStageFlagBits::eCompute, .offset = 0, .size = 12};
        const vk::DescriptorSetLayout set_layout = *copy_desc_layout;
        copy_pipeline_layout = Check(device.createPipelineLayoutUnique({
            .setLayoutCount = 1,
            .pSetLayouts = &set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push_range,
        }));
        const auto module = CompileSPV(COPY_WORDS_COMP, device);
        auto [result, pipeline] = device.createComputePipelineUnique(
            VK_NULL_HANDLE, vk::ComputePipelineCreateInfo{
                                .stage = {.stage = vk::ShaderStageFlagBits::eCompute,
                                          .module = module,
                                          .pName = "main"},
                                .layout = *copy_pipeline_layout,
                            });
        device.destroyShaderModule(module);
        if (result != vk::Result::eSuccess) {
            return false;
        }
        copy_pipeline = std::move(pipeline);
        std::printf("lbppc-intel: copies out of the game memory arena use a compute shader\n");
        std::fflush(stdout);
    }

    bool needs_flush = false;
    for (const auto& copy : copies) {
        needs_flush |= IsBufferAccessed(src, copy.srcOffset, copy.size);
        needs_flush |= IsBufferAccessed(dst, copy.dstOffset, copy.size, true);
    }
    if (needs_flush) {
        FlushBarriers();
    }

    const u64 align = std::max<u64>(instance.StorageMinAlignment(), 4);
    struct Job {
        vk::DescriptorBufferInfo src_info, dst_info;
        std::array<u32, 3> params;
        u32 groups_x, groups_y;
    };
    std::vector<Job> jobs;
    constexpr u64 MaxWords = 64ull << 20; // 256 MiB per dispatch
    for (const auto& copy : copies) {
        for (u64 done = 0; done < copy.size;) {
            const u64 bytes = std::min<u64>(copy.size - done, MaxWords * 4);
            const u64 s = copy.srcOffset + done, d = copy.dstOffset + done;
            const u64 s_base = Common::AlignDown(s, align), d_base = Common::AlignDown(d, align);
            const u32 words = u32(bytes / 4);
            const u32 groups = (words + 63) / 64;
            jobs.push_back({
                .src_info = {src->Handle(), s_base, (s - s_base) + bytes},
                .dst_info = {dst->Handle(), d_base, (d - d_base) + bytes},
                .params = {words, u32((s - s_base) / 4), u32((d - d_base) / 4)},
                .groups_x = std::min<u32>(groups, 65535u),
                .groups_y = (groups + 65534u) / 65535u,
            });
            done += bytes;
        }
    }
    scheduler.Record([jobs = std::move(jobs), pipeline = *copy_pipeline,
                      layout = *copy_pipeline_layout](vk::CommandBuffer cmdbuf) {
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
        for (const auto& job : jobs) {
            const std::array<vk::WriteDescriptorSet, 2> writes = {{
                {.dstBinding = 0, .descriptorCount = 1,
                 .descriptorType = vk::DescriptorType::eStorageBuffer,
                 .pBufferInfo = &job.src_info},
                {.dstBinding = 1, .descriptorCount = 1,
                 .descriptorType = vk::DescriptorType::eStorageBuffer,
                 .pBufferInfo = &job.dst_info},
            }};
            cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, layout, 0, writes);
            cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eCompute, 0, 12,
                                 job.params.data());
            cmdbuf.dispatch(job.groups_x, job.groups_y, 1);
        }
    });
    for (const auto& copy : copies) {
        AccessBuffer(src, copy.srcOffset, copy.size, vk::PipelineStageFlagBits2::eComputeShader,
                     vk::AccessFlagBits2::eShaderStorageRead);
        AccessBuffer(dst, copy.dstOffset, copy.size, vk::PipelineStageFlagBits2::eComputeShader,
                     vk::AccessFlagBits2::eShaderStorageWrite);
    }
    return true;
}

bool Runtime::DownloadImageCompute(VideoCore::Image* src, const VideoCore::Buffer* dst,
                                   std::span<const vk::BufferImageCopy> copies) {
    const auto& info = src->info;
    const u32 texel_bytes = info.num_bits / 8;
    if (info.props.is_depth || info.props.is_block || info.props.is_volume ||
        info.num_samples != 1 || info.num_bits % 8 != 0 ||
        (texel_bytes != 1 && texel_bytes != 2 && texel_bytes != 4 && texel_bytes != 8 &&
         texel_bytes != 16)) {
        return false;
    }
    for (const auto& copy : copies) {
        const u32 row_len = copy.bufferRowLength ? copy.bufferRowLength : copy.imageExtent.width;
        if ((copy.bufferOffset & 3) || ((row_len * texel_bytes) & 3) ||
            ((copy.imageExtent.width * texel_bytes) & 3) || copy.imageExtent.depth != 1 ||
            copy.imageOffset.z != 0 ||
            !(copy.imageSubresource.aspectMask & vk::ImageAspectFlagBits::eColor)) {
            return false;
        }
    }
    const auto device = instance.GetDevice();
    if (!image_copy_pipeline) {
        const std::array<vk::DescriptorSetLayoutBinding, 2> bindings = {{
            {.binding = 0, .descriptorType = vk::DescriptorType::eSampledImage,
             .descriptorCount = 1, .stageFlags = vk::ShaderStageFlagBits::eCompute},
            {.binding = 1, .descriptorType = vk::DescriptorType::eStorageBuffer,
             .descriptorCount = 1, .stageFlags = vk::ShaderStageFlagBits::eCompute},
        }};
        image_copy_desc_layout = Check(device.createDescriptorSetLayoutUnique({
            .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
            .bindingCount = u32(bindings.size()),
            .pBindings = bindings.data(),
        }));
        const vk::PushConstantRange push_range{
            .stageFlags = vk::ShaderStageFlagBits::eCompute, .offset = 0, .size = 36};
        const vk::DescriptorSetLayout set_layout = *image_copy_desc_layout;
        image_copy_pipeline_layout = Check(device.createPipelineLayoutUnique({
            .setLayoutCount = 1,
            .pSetLayouts = &set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push_range,
        }));
        const auto module = CompileSPV(IMAGE_TO_WORDS_COMP, device);
        auto [result, pipeline] = device.createComputePipelineUnique(
            VK_NULL_HANDLE, vk::ComputePipelineCreateInfo{
                                .stage = {.stage = vk::ShaderStageFlagBits::eCompute,
                                          .module = module,
                                          .pName = "main"},
                                .layout = *image_copy_pipeline_layout,
                            });
        device.destroyShaderModule(module);
        if (result != vk::Result::eSuccess) {
            return false;
        }
        image_copy_pipeline = std::move(pipeline);
        std::printf("lbppc-intel: image downloads use a compute shader\n");
        std::fflush(stdout);
    }
    vk::Format view_format{};
    switch (texel_bytes) {
    case 1: view_format = vk::Format::eR8Uint; break;
    case 2: view_format = vk::Format::eR16Uint; break;
    case 4: view_format = vk::Format::eR32Uint; break;
    case 8: view_format = vk::Format::eR32G32Uint; break;
    default: view_format = vk::Format::eR32G32B32A32Uint; break;
    }

    SetBackingSamples(src, src->info.num_samples);
    scheduler.EndRendering();
    bool needs_flush = Transit(src, vk::ImageLayout::eGeneral,
                               vk::PipelineStageFlagBits2::eComputeShader,
                               vk::AccessFlagBits2::eShaderSampledRead);
    for (const auto& copy : copies) {
        const auto copy_size = BufferImageCopySize(copy, src->info.pixel_format);
        needs_flush |= IsBufferAccessed(dst, copy.bufferOffset, copy_size, true);
    }
    if (needs_flush) {
        FlushBarriers();
    }

    const u64 align = std::max<u64>(instance.StorageMinAlignment(), 4);
    struct Job {
        vk::ImageView view;
        vk::DescriptorBufferInfo dst_info;
        std::array<u32, 9> params;
        u32 groups_x, groups_y;
    };
    std::vector<Job> jobs;
    std::vector<vk::ImageView> views;
    const vk::ImageViewUsageCreateInfo view_usage{.usage = vk::ImageUsageFlagBits::eSampled};
    for (const auto& copy : copies) {
        const auto& sub = copy.imageSubresource;
        const u32 row_len = copy.bufferRowLength ? copy.bufferRowLength : copy.imageExtent.width;
        const u32 img_h = copy.bufferImageHeight ? copy.bufferImageHeight : copy.imageExtent.height;
        const u32 layers = std::max(sub.layerCount, 1u);
        auto [res, view] = device.createImageView({
            .pNext = &view_usage,
            .image = src->GetImage(),
            .viewType = vk::ImageViewType::e2DArray,
            .format = view_format,
            .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor,
                                 .baseMipLevel = sub.mipLevel,
                                 .levelCount = 1,
                                 .baseArrayLayer = sub.baseArrayLayer,
                                 .layerCount = layers},
        });
        if (res != vk::Result::eSuccess) {
            for (const auto v : views) {
                device.destroyImageView(v);
            }
            return false;
        }
        views.push_back(view);
        const u64 d = copy.bufferOffset;
        const u64 d_base = Common::AlignDown(d, align);
        const u64 row_words = u64(row_len) * texel_bytes / 4;
        const u64 layer_words = row_words * img_h;
        const u64 span_bytes = layer_words * 4 * layers;
        const u32 words =
            u32((copy.imageExtent.width * texel_bytes / 4) * copy.imageExtent.height * layers);
        const u32 groups = (words + 63) / 64;
        jobs.push_back({
            .view = view,
            .dst_info = {dst->Handle(), d_base, (d - d_base) + span_bytes},
            .params = {copy.imageExtent.width, copy.imageExtent.height, layers, u32(row_words),
                       u32(layer_words), u32((d - d_base) / 4), texel_bytes,
                       u32(copy.imageOffset.x), u32(copy.imageOffset.y)},
            .groups_x = std::min<u32>(groups, 65535u),
            .groups_y = (groups + 65534u) / 65535u,
        });
    }
    scheduler.Record([jobs = std::move(jobs), pipeline = *image_copy_pipeline,
                      layout = *image_copy_pipeline_layout](vk::CommandBuffer cmdbuf) {
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
        for (const auto& job : jobs) {
            const vk::DescriptorImageInfo image_info{.imageView = job.view,
                                                     .imageLayout = vk::ImageLayout::eGeneral};
            const std::array<vk::WriteDescriptorSet, 2> writes = {{
                {.dstBinding = 0, .descriptorCount = 1,
                 .descriptorType = vk::DescriptorType::eSampledImage, .pImageInfo = &image_info},
                {.dstBinding = 1, .descriptorCount = 1,
                 .descriptorType = vk::DescriptorType::eStorageBuffer,
                 .pBufferInfo = &job.dst_info},
            }};
            cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, layout, 0, writes);
            cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eCompute, 0, 36,
                                 job.params.data());
            cmdbuf.dispatch(job.groups_x, job.groups_y, 1);
        }
    });
    scheduler.DeferOperation([device, views = std::move(views)] {
        for (const auto v : views) {
            device.destroyImageView(v);
        }
    });
    for (const auto& copy : copies) {
        const auto copy_size = BufferImageCopySize(copy, src->info.pixel_format);
        AccessBuffer(dst, copy.bufferOffset, copy_size, vk::PipelineStageFlagBits2::eComputeShader,
                     vk::AccessFlagBits2::eShaderStorageWrite);
    }
    return true;
}

void Runtime::CopyBuffer(const VideoCore::Buffer* src, const VideoCore::Buffer* dst,
                         std::span<const vk::BufferCopy> copies) {
    scheduler.EndRendering();
    // lbppc-intel: transfer copies out of the sparse arena read zeros on Intel's Windows driver.
    static const bool sparse_copy_compute = [this] {
        if (const char* env = std::getenv("LBPPC_SPARSE_COPY_COMPUTE")) {
            return env[0] == '1';
        }
        return instance.GetDriverID() == vk::DriverId::eIntelProprietaryWindows;
    }();
    // Writes into the arena too (they were lost for some ranges); LBPPC_SPARSE_COPY_DST=0 keeps
    // transfer copies for them.
    static const bool sparse_dst_compute = [] {
        const char* env = std::getenv("LBPPC_SPARSE_COPY_DST");
        return !(env && env[0] == '0');
    }();
    if (sparse_copy_compute &&
        (src->mem_type == VideoCore::MemoryType::Sparse ||
         (sparse_dst_compute && dst->mem_type == VideoCore::MemoryType::Sparse)) &&
        CopyBufferCompute(src, dst, copies)) {
        return;
    }
    // lbppc-intel test: live copy_all_compute=1: every buffer copy with a host-memory side too.
    if (LbppcLive::Value("copy_all_compute", 0) == 1 &&
        (src->mem_type != VideoCore::MemoryType::DeviceLocal ||
         dst->mem_type != VideoCore::MemoryType::DeviceLocal) &&
        CopyBufferCompute(src, dst, copies)) {
        return;
    }

    // lbp3: many regions (HLE copy shaders) are tracked as one bounding range per buffer:
    // conservative for barriers, and two tree lookups instead of two per region.
    const bool bounded = copies.size() > 4;
    u64 src_min = ~0ULL, src_max = 0, dst_min = ~0ULL, dst_max = 0;
    if (bounded) {
        for (const auto& copy : copies) {
            src_min = std::min<u64>(src_min, copy.srcOffset);
            src_max = std::max<u64>(src_max, copy.srcOffset + copy.size);
            dst_min = std::min<u64>(dst_min, copy.dstOffset);
            dst_max = std::max<u64>(dst_max, copy.dstOffset + copy.size);
        }
    }

    bool needs_flush{};
    if (bounded) {
        needs_flush = IsBufferAccessed(src, src_min, src_max - src_min) ||
                      IsBufferAccessed(dst, dst_min, dst_max - dst_min, true);
    } else {
        for (const auto& copy : copies) {
            needs_flush |= IsBufferAccessed(src, copy.srcOffset, copy.size);
            needs_flush |= IsBufferAccessed(dst, copy.dstOffset, copy.size, true);
        }
    }
    if (needs_flush) {
        FlushBarriers();
    }

    scheduler.Record([src_handle = src->Handle(), dst_handle = dst->Handle(),
                      regions = scheduler.RecordData(copies)](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyBuffer(src_handle, dst_handle, regions.size(), regions.data());
    });

    if (bounded) {
        AccessBuffer(src, src_min, src_max - src_min, vk::PipelineStageFlagBits2::eCopy,
                     vk::AccessFlagBits2::eTransferRead);
        AccessBuffer(dst, dst_min, dst_max - dst_min, vk::PipelineStageFlagBits2::eCopy,
                     vk::AccessFlagBits2::eTransferWrite);
        return;
    }
    for (const auto& copy : copies) {
        AccessBuffer(src, copy.srcOffset, copy.size, vk::PipelineStageFlagBits2::eCopy,
                     vk::AccessFlagBits2::eTransferRead);
        AccessBuffer(dst, copy.dstOffset, copy.size, vk::PipelineStageFlagBits2::eCopy,
                     vk::AccessFlagBits2::eTransferWrite);
    }
}

void Runtime::FillBuffer(const VideoCore::Buffer* dst, u64 offset, u64 size, u32 value) {
    scheduler.EndRendering();

    if (IsBufferAccessed(dst, offset, size, true)) {
        FlushBarriers();
    }

    scheduler.Record([handle = dst->Handle(), offset, size, value](vk::CommandBuffer cmdbuf) {
        cmdbuf.fillBuffer(handle, offset, size, value);
    });

    AccessBuffer(dst, offset, size, vk::PipelineStageFlagBits2::eClear,
                 vk::AccessFlagBits2::eTransferWrite);
}

void Runtime::InlineData(VideoCore::Buffer* dst, u64 offset, u32 value) {
    scheduler.EndRendering();

    if (IsBufferAccessed(dst, offset, sizeof(value), true)) {
        FlushBarriers();
    }

    scheduler.Record([handle = dst->Handle(), offset, value](vk::CommandBuffer cmdbuf) {
        cmdbuf.updateBuffer(handle, offset, sizeof(value), &value);
    });

    AccessBuffer(dst, offset, sizeof(value), vk::PipelineStageFlagBits2::eCopy,
                 vk::AccessFlagBits2::eTransferWrite);
}

bool Runtime::Transit(VideoCore::Image* image, vk::ImageLayout dst_layout,
                      vk::PipelineStageFlags2 dst_stage, vk::AccessFlags2 dst_access,
                      std::optional<VideoCore::SubresourceRange> subres_range) {
    BeforeImageAccess();
    if (scene_targets) scene_targets->NativeAccess(*image, dst_access);
    const size_t prev_num_barriers = static_cast<size_t>(image_barriers.size());
    image->GetBarriers(image_barriers, dst_layout, dst_access, dst_stage, subres_range);
    return image_barriers.size() != prev_num_barriers;
}

Runtime::TransferMark::TransferMark(Runtime& runtime, const char* what,
                                    const VideoCore::Image& image) {
    profiler = GpuProfiler::Get();
    if (!profiler || !profiler->Records(&runtime.scheduler)) {
        profiler = nullptr;
        return;
    }
    resume = profiler->Current();
    const auto& info = image.info;
    const u64 key = (u64(reinterpret_cast<uintptr_t>(what)) << 20) ^
                    (u64(info.pixel_format) << 40) ^ (u64(info.size.width) << 16) ^
                    info.size.height ^ 0x7A5Full;
    profiler->Mark(key, [&] {
        return fmt::format("{} {} {}x{}", what, vk::to_string(info.pixel_format),
                           info.size.width, info.size.height);
    });
}

Runtime::TransferMark::~TransferMark() {
    if (profiler && resume) {
        profiler->Resume(resume);
    }
}

namespace {
bool SparseDetour(const Instance& instance, const VideoCore::Buffer* buffer) {
    static const bool enabled = [&] {
        if (const char* env = std::getenv("LBPPC_SPARSE_COPY_COMPUTE")) {
            return env[0] == '1';
        }
        return instance.GetDriverID() == vk::DriverId::eIntelProprietaryWindows;
    }();
    return enabled && buffer->mem_type == VideoCore::MemoryType::Sparse;
}
} // namespace

void Runtime::UploadImage(VideoCore::Image* dst, const VideoCore::Buffer* src,
                          std::span<const vk::BufferImageCopy> upload_copies) {
    // lbppc-intel: copyBufferToImage out of the sparse arena reads zeros on Intel: the bytes go
    // through a staging buffer by the compute copy first.
    // lbppc-intel: copyBufferToImage out of host-memory staging also comes out empty on Intel's
    // Gen9 Windows driver (linear textures such as the UI glyph atlas: no text anywhere); those
    // go through the compute copy too. LBPPC_UPLOAD_DETOUR=0/1 overrides.
    static const bool host_detour = [&] {
        if (const char* env = std::getenv("LBPPC_UPLOAD_DETOUR")) {
            return env[0] == '1';
        }
        return instance.GetDriverID() == vk::DriverId::eIntelProprietaryWindows;
    }();
    const u64 live_detour = LbppcLive::Value("upload_detour", 2);
    const bool detour = SparseDetour(instance, src) ||
                        ((live_detour == 2 ? host_detour : live_detour == 1) &&
                         src->mem_type != VideoCore::MemoryType::DeviceLocal);
    if (detour && !upload_copies.empty()) {
        u64 lo = ~0ull, hi = 0;
        for (const auto& copy : upload_copies) {
            lo = std::min<u64>(lo, copy.bufferOffset);
            hi = std::max<u64>(hi, copy.bufferOffset +
                                       BufferImageCopySize(copy, dst->info.pixel_format));
        }
        const u64 lo4 = Common::AlignDown(lo, 4);
        const u64 hi4 = std::min<u64>(Common::AlignUp(hi, 4), src->SizeBytes());
        const auto staging = staging_pool.Request(hi4 - lo4, VideoCore::MemoryType::DeviceLocal,
                                                  instance.StorageMinAlignment());
        const vk::BufferCopy region{lo4, staging.offset, hi4 - lo4};
        if (((hi4 - lo4) & 3) == 0 && CopyBufferCompute(src, staging.buffer, std::span{&region, 1})) {
            boost::container::small_vector<vk::BufferImageCopy, 16> moved(upload_copies.begin(),
                                                                          upload_copies.end());
            for (auto& copy : moved) {
                copy.bufferOffset = copy.bufferOffset - lo4 + staging.offset;
            }
            UploadImage(dst, staging.buffer, moved);
            return;
        }
    }
    VideoCore::WatchImage("upload", *dst, 0, {});
    SetBackingSamples(dst, dst->info.num_samples, false);
    scheduler.EndRendering();
    const TransferMark mark{*this, "image upload", *dst};

    bool needs_flush =
        Transit(dst, vk::ImageLayout::eTransferDstOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferWrite);
    for (const auto& copy : upload_copies) {
        const auto copy_size = BufferImageCopySize(copy, HostFormat(*dst));
        needs_flush |= IsBufferAccessed(src, copy.bufferOffset, copy_size);
    }
    if (needs_flush) {
        FlushBarriers();
    }

    scheduler.Record([src_handle = src->Handle(), image = dst->GetImage(),
                      regions = scheduler.RecordData(upload_copies)](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyBufferToImage(src_handle, image, vk::ImageLayout::eTransferDstOptimal,
                                 regions.size(), regions.data());
    });

    for (const auto& copy : upload_copies) {
        const auto copy_size = BufferImageCopySize(copy, HostFormat(*dst));
        AccessBuffer(src, copy.bufferOffset, copy_size, vk::PipelineStageFlagBits2::eCopy,
                     vk::AccessFlagBits2::eTransferRead);
    }

    dst->flags &= ~(VideoCore::ImageFlagBits::Dirty | VideoCore::ImageFlagBits::NotInBuffer);
}

void Runtime::CopyAliasImage(VideoCore::Image* src, VideoCore::Image* dst,
                             const vk::Extent3D& extent) {
    SetBackingSamples(src, src->info.num_samples);
    SetBackingSamples(dst, dst->info.num_samples);
    scheduler.EndRendering();
    const TransferMark mark{*this, "image alias copy", *dst};
    const u32 layers = std::min(src->info.resources.layers, dst->info.resources.layers);
    const vk::ImageCopy region{
        .srcSubresource{.aspectMask = vk::ImageAspectFlagBits::eColor, .layerCount = layers},
        .dstSubresource{.aspectMask = vk::ImageAspectFlagBits::eColor, .layerCount = layers},
        .extent = extent,
    };
    bool needs_flush =
        Transit(src, vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferRead);
    needs_flush |= Transit(dst, vk::ImageLayout::eTransferDstOptimal,
                           vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite);
    if (needs_flush) {
        FlushBarriers();
    }
    scheduler.Record([src_image = src->GetImage(), dst_image = dst->GetImage(),
                      region](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyImage(src_image, vk::ImageLayout::eTransferSrcOptimal, dst_image,
                         vk::ImageLayout::eTransferDstOptimal, region);
    });
}

void Runtime::CopyImageRows(VideoCore::Image* src, VideoCore::Image* dst, u32 dst_y,
                            const vk::Extent3D& extent) {
    SetBackingSamples(src, src->info.num_samples);
    SetBackingSamples(dst, dst->info.num_samples);
    scheduler.EndRendering();
    const TransferMark mark{*this, "image atlas copy", *dst};
    const vk::ImageCopy region{
        .srcSubresource{.aspectMask = vk::ImageAspectFlagBits::eColor, .layerCount = 1},
        .dstSubresource{.aspectMask = vk::ImageAspectFlagBits::eColor, .layerCount = 1},
        .dstOffset = {0, s32(dst_y), 0},
        .extent = extent,
    };
    bool needs_flush =
        Transit(src, vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferRead);
    needs_flush |= Transit(dst, vk::ImageLayout::eTransferDstOptimal,
                           vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite);
    if (needs_flush) {
        FlushBarriers();
    }
    scheduler.Record([src_image = src->GetImage(), dst_image = dst->GetImage(),
                      region](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyImage(src_image, vk::ImageLayout::eTransferSrcOptimal, dst_image,
                         vk::ImageLayout::eTransferDstOptimal, region);
    });
}

vk::Format Runtime::HostFormat(const VideoCore::Image& image) const {
    return instance.GetSupportedFormat(image.info.pixel_format, image.format_features);
}

u64 Runtime::DownloadSize(const VideoCore::Image& image,
                          std::span<const vk::BufferImageCopy> copies) const {
    const vk::Format format = HostFormat(image);
    u64 end = 0;
    for (const auto& copy : copies) {
        end = std::max<u64>(end, copy.bufferOffset + BufferImageCopySize(copy, format));
    }
    return end;
}

bool Runtime::DownloadImage(VideoCore::Image* src, const VideoCore::Buffer* dst,
                            std::span<const vk::BufferImageCopy> download_copies) {
    // lbp3 (cf. shadPS4 #4816): a copy past the end of the destination buffer loses the device.
    // The size follows the host format, which can be larger than the guest's (a D16S8 image is
    // D24S8 or D32S8 on NVIDIA). Such a download is dropped with a warning instead.
    if (const u64 needed = DownloadSize(*src, download_copies); needed > dst->SizeBytes()) {
        static std::atomic<u32> warnings{0};
        if (warnings.fetch_add(1, std::memory_order_relaxed) < 16) {
            std::printf("GPU: WARNING image download of %#llx (%ux%u %s) needs %llu bytes, "
                        "buffer has %llu: skipped\n",
                        static_cast<unsigned long long>(src->info.guest_address),
                        src->info.size.width, src->info.size.height,
                        vk::to_string(HostFormat(*src)).c_str(),
                        static_cast<unsigned long long>(needed),
                        static_cast<unsigned long long>(dst->SizeBytes()));
        }
        return false;
    }
    // lbppc-intel: copyImageToBuffer into the sparse arena is lost on Intel: into a staging
    // buffer first, then into the arena by the compute copy.
    // lbppc-intel test: live download_detour=1: downloads into host memory the same way.
    const bool download_detour =
        SparseDetour(instance, dst) || (LbppcLive::Value("download_detour", 0) == 1 &&
                                        dst->mem_type != VideoCore::MemoryType::DeviceLocal);
    if (download_detour && !download_copies.empty()) {
        u64 lo = ~0ull, hi = 0;
        for (const auto& copy : download_copies) {
            lo = std::min<u64>(lo, copy.bufferOffset);
            hi = std::max<u64>(hi, copy.bufferOffset +
                                       BufferImageCopySize(copy, src->info.pixel_format));
        }
        const u64 lo4 = Common::AlignDown(lo, 4);
        const u64 hi4 = Common::AlignUp(hi, 4);
        if ((lo & 3) == 0 && (hi & 3) == 0 && hi4 <= dst->SizeBytes()) {
            const auto staging = staging_pool.Request(hi4 - lo4, VideoCore::MemoryType::DeviceLocal,
                                                      instance.StorageMinAlignment());
            boost::container::small_vector<vk::BufferImageCopy, 16> moved(download_copies.begin(),
                                                                          download_copies.end());
            for (auto& copy : moved) {
                copy.bufferOffset = copy.bufferOffset - lo4 + staging.offset;
            }
            DownloadImage(src, staging.buffer, moved);
            const vk::BufferCopy region{staging.offset, lo4, hi4 - lo4};
            if (CopyBufferCompute(staging.buffer, dst, std::span{&region, 1})) {
                return true;
            }
            // Unaligned for the compute copy: fall through to the plain way.
        }
    }
    // lbppc-intel: copyImageToBuffer writes are lost on Intel's Gen9 Windows driver (render
    // targets written back to game memory kept stale data: the Pod scene came back as a G-buffer
    // clear colour, so only bloom reached the screen). A compute shader copies instead.
    // LBPPC_DOWNLOAD_COMPUTE=0/1 overrides; live download_compute=0/1 too.
    static const bool download_compute = [&] {
        if (const char* env = std::getenv("LBPPC_DOWNLOAD_COMPUTE")) {
            return env[0] == '1';
        }
        return instance.GetDriverID() == vk::DriverId::eIntelProprietaryWindows;
    }();
    const u64 live_download = LbppcLive::Value("download_compute", 2);
    if ((live_download == 2 ? download_compute : live_download == 1) && !download_copies.empty() &&
        DownloadImageCompute(src, dst, download_copies)) {
        return true;
    }
    SetBackingSamples(src, src->info.num_samples);
    scheduler.EndRendering();
    const TransferMark mark{*this, "image download", *src};

    bool needs_flush =
        Transit(src, vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferRead);
    const vk::Format host_format = HostFormat(*src);
    for (const auto& copy : download_copies) {
        const auto copy_size = BufferImageCopySize(copy, host_format);
        needs_flush |= IsBufferAccessed(dst, copy.bufferOffset, copy_size, true);
    }
    if (needs_flush) {
        FlushBarriers();
    }

    scheduler.Record([image = src->GetImage(), buffer = dst->Handle(),
                      regions = scheduler.RecordData(download_copies)](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyImageToBuffer(image, vk::ImageLayout::eTransferSrcOptimal, buffer,
                                 regions.size(), regions.data());
    });

    for (const auto& copy : download_copies) {
        const auto copy_size = BufferImageCopySize(copy, host_format);
        AccessBuffer(dst, copy.bufferOffset, copy_size, vk::PipelineStageFlagBits2::eCopy,
                     vk::AccessFlagBits2::eTransferWrite);
    }
    return true;
}

void Runtime::CopyImage(VideoCore::Image* src, VideoCore::Image* dst) {
    VideoCore::WatchImage("copy_image", *dst, 0, {});
    const u32 num_mips = std::min(src->info.resources.levels, dst->info.resources.levels);

    // Format mismatch warning (safe but useful)
    if (src->info.pixel_format != dst->info.pixel_format) {
        LOG_DEBUG(Render_Vulkan,
                  "Copy between different formats: src={}, dst={}. "
                  "Result may be undefined.",
                  vk::to_string(src->info.pixel_format), vk::to_string(dst->info.pixel_format));
    }

    const u32 base_width = src->info.size.width;
    const u32 base_height = src->info.size.height;
    const u32 base_depth =
        dst->info.type == AmdGpu::ImageType::Color3D ? dst->info.size.depth : src->info.size.depth;

    // Match sample count before copying
    SetBackingSamples(dst, dst->info.num_samples, false);
    SetBackingSamples(src, src->info.num_samples);

    boost::container::small_vector<vk::ImageCopy, 8> regions;

    const vk::ImageAspectFlags src_aspect = src->aspect_mask & ~vk::ImageAspectFlagBits::eStencil;
    const vk::ImageAspectFlags dst_aspect = dst->aspect_mask & ~vk::ImageAspectFlagBits::eStencil;

    const bool src_is_2d = ConvertImageType(src->info.type) == vk::ImageType::e2D;
    const bool src_is_3d = ConvertImageType(src->info.type) == vk::ImageType::e3D;

    const bool dst_is_2d = ConvertImageType(dst->info.type) == vk::ImageType::e2D;
    const bool dst_is_3d = ConvertImageType(dst->info.type) == vk::ImageType::e3D;

    const bool is_2d_to_3d = src_is_2d && dst_is_3d;
    const bool is_3d_to_2d = src_is_3d && dst_is_2d;
    const bool is_same_type = !is_2d_to_3d && !is_3d_to_2d;

    for (u32 mip = 0; mip < num_mips; ++mip) {
        const u32 mip_w = std::max(base_width >> mip, 1u);
        const u32 mip_h = std::max(base_height >> mip, 1u);
        const u32 mip_d = std::max(base_depth >> mip, 1u);

        const auto [src_layers, dst_layers] = SanitizeCopyLayers(src->info, dst->info, mip_d);

        vk::ImageCopy region{};
        region.srcSubresource.aspectMask = src_aspect;
        region.srcSubresource.mipLevel = mip;
        region.srcSubresource.baseArrayLayer = 0;
        region.dstSubresource.aspectMask = dst_aspect;
        region.dstSubresource.mipLevel = mip;
        region.dstSubresource.baseArrayLayer = 0;

        if (is_same_type) {
            // 2D->2D OR 3D->3D
            if (src_is_3d) {
                // 3D images must use layerCount=1
                region.srcSubresource.layerCount = 1;
                region.dstSubresource.layerCount = 1;
                region.extent = vk::Extent3D(mip_w, mip_h, mip_d);
            } else {
                // Array images
                const u32 copy_layers = std::min(src_layers, dst_layers);
                region.srcSubresource.layerCount = copy_layers;
                region.dstSubresource.layerCount = copy_layers;
                region.extent = vk::Extent3D(mip_w, mip_h, 1);
            }
        } else if (is_2d_to_3d) {
            // 2D array -> 3D volume
            region.srcSubresource.layerCount = src_layers;
            region.dstSubresource.layerCount = 1;
            region.extent = vk::Extent3D(mip_w, mip_h, src_layers);
        } else if (is_3d_to_2d) {
            // 3D volume -> 2D array
            region.srcSubresource.layerCount = 1;
            region.dstSubresource.layerCount = dst_layers;
            region.extent = vk::Extent3D(mip_w, mip_h, dst_layers);
        }

        regions.push_back(region);
    }

    scheduler.EndRendering();

    bool needs_flush =
        Transit(src, vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferRead);
    needs_flush |= Transit(dst, vk::ImageLayout::eTransferDstOptimal,
                           vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite);
    if (needs_flush) {
        FlushBarriers();
    }

    scheduler.Record([src_image = src->GetImage(), dst_image = dst->GetImage(),
                      regions](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyImage(src_image, vk::ImageLayout::eTransferSrcOptimal, dst_image,
                         vk::ImageLayout::eTransferDstOptimal, regions);
    });

    dst->flags |= (src->flags & VideoCore::ImageFlagBits::GpuModified);
    dst->flags &= ~VideoCore::ImageFlagBits::Dirty;
    dst->MarkGpuWritten();
}

void Runtime::CopyImageWithBuffer(VideoCore::Image* src, VideoCore::Image* dst,
                                  const VideoCore::Buffer* buffer, u64 offset) {
    VideoCore::WatchImage("copy_image_buf", *dst, 0, {});
    const u32 num_mips = std::min(src->info.resources.levels, dst->info.resources.levels);
    const u32 num_layers = std::min(src->info.resources.layers, dst->info.resources.layers);
    ASSERT(num_mips == 1);

    SetBackingSamples(dst, dst->info.num_samples, false);
    SetBackingSamples(src, src->info.num_samples);

    vk::BufferImageCopy buffer_copy = {
        .bufferOffset = offset,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource{
            .aspectMask = src->aspect_mask & ~vk::ImageAspectFlagBits::eStencil,
            .mipLevel = 0u,
            .baseArrayLayer = 0,
            .layerCount = num_layers,
        },
        .imageOffset = {0, 0, 0},
        .imageExtent = {src->info.size.width, src->info.size.height, src->info.size.depth},
    };
    const auto copy_size = BufferImageCopySize(buffer_copy, HostFormat(*src));
    auto upload_check = buffer_copy;
    upload_check.imageSubresource.aspectMask =
        dst->aspect_mask & ~vk::ImageAspectFlagBits::eStencil;
    // lbppc (merge M-R7): spelled out for gcc-14, where the braced list was ambiguous (Linux build).
    upload_check.imageExtent = vk::Extent3D{u32(dst->info.size.width), u32(dst->info.size.height),
                                            u32(dst->info.size.depth)};
    const u64 needed = std::max<u64>(copy_size, BufferImageCopySize(upload_check, HostFormat(*dst)));
    if (offset + needed > buffer->SizeBytes()) {
        // lbp3 (cf. shadPS4 #4816): a copy past the buffer's end loses the device.
        static std::atomic<u32> warnings{0};
        if (warnings.fetch_add(1, std::memory_order_relaxed) < 16) {
            std::printf("GPU: WARNING depth/color copy of %#llx needs %llu bytes, buffer has "
                        "%llu: skipped\n",
                        static_cast<unsigned long long>(src->info.guest_address),
                        static_cast<unsigned long long>(needed),
                        static_cast<unsigned long long>(buffer->SizeBytes() - offset));
        }
        return;
    }

    scheduler.EndRendering();

    bool needs_flush =
        Transit(src, vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferRead);
    needs_flush |= Transit(dst, vk::ImageLayout::eTransferDstOptimal,
                           vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite);
    needs_flush |= IsBufferAccessed(buffer, offset, copy_size);
    if (needs_flush) {
        FlushBarriers();
    }

    const auto download_copy = buffer_copy;
    buffer_copy.imageSubresource.aspectMask = dst->aspect_mask & ~vk::ImageAspectFlagBits::eStencil;
    scheduler.Record([src_image = src->GetImage(), dst_image = dst->GetImage(),
                      handle = buffer->Handle(), download_copy,
                      upload_copy = buffer_copy](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyImageToBuffer(src_image, vk::ImageLayout::eTransferSrcOptimal, handle,
                                 download_copy);
        const vk::MemoryBarrier2 post_copy_barrier = {
            .srcStageMask = vk::PipelineStageFlagBits2::eCopy,
            .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
            .dstStageMask = vk::PipelineStageFlagBits2::eCopy,
            .dstAccessMask = vk::AccessFlagBits2::eTransferRead,
        };
        cmdbuf.pipelineBarrier2(vk::DependencyInfo{
            .dependencyFlags = vk::DependencyFlagBits::eByRegion,
            .memoryBarrierCount = 1u,
            .pMemoryBarriers = &post_copy_barrier,
        });
        cmdbuf.copyBufferToImage(handle, dst_image, vk::ImageLayout::eTransferDstOptimal,
                                 upload_copy);
    });

    dst->flags |= (src->flags & VideoCore::ImageFlagBits::GpuModified);
    dst->flags &= ~VideoCore::ImageFlagBits::Dirty;
    dst->MarkGpuWritten();
}

void Runtime::CopyMip(VideoCore::Image* src, VideoCore::Image* dst, u32 mip, u32 slice) {
    VideoCore::WatchImage("copy_mip", *dst, 0, {});
    const auto dst_dim = dst->info.props.is_block ? 2 : 0;
    const auto mip_block_w = std::max(dst->info.size.width >> (mip + dst_dim), 1u);
    const auto mip_block_h = std::max(dst->info.size.height >> (mip + dst_dim), 1u);
    const auto mip_block_p = std::max<u32>(dst->info.mips_layout[mip].pitch >> dst_dim, 1u);

    const auto src_dim = src->info.props.is_block ? 2 : 0;
    ASSERT(mip_block_w == (src->info.size.width >> src_dim));
    ASSERT(mip_block_h == (src->info.size.height >> src_dim));
    ASSERT(mip_block_p == (src->info.pitch >> src_dim));

    const auto [src_layers, dst_layers] =
        SanitizeCopyLayers(src->info, dst->info, src->info.size.depth);

    const vk::ImageCopy image_copy{
        .srcSubresource{
            .aspectMask = src->aspect_mask,
            .mipLevel = 0,
            .baseArrayLayer = 0,
            .layerCount = src_layers,
        },
        .dstSubresource{
            .aspectMask = src->aspect_mask,
            .mipLevel = mip,
            .baseArrayLayer = slice,
            .layerCount = dst_layers,
        },
        .extent = {src->info.size.width, src->info.size.height, src->info.size.depth},
    };

    SetBackingSamples(dst, dst->info.num_samples);
    SetBackingSamples(src, src->info.num_samples);

    scheduler.EndRendering();

    bool needs_flush =
        Transit(src, vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferRead);
    needs_flush |= Transit(dst, vk::ImageLayout::eTransferDstOptimal,
                           vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite);
    if (needs_flush) {
        FlushBarriers();
    }

    scheduler.Record([src_image = src->GetImage(), dst_image = dst->GetImage(),
                      image_copy](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyImage(src_image, vk::ImageLayout::eTransferSrcOptimal, dst_image,
                         vk::ImageLayout::eTransferDstOptimal, image_copy);
    });

    dst->flags |= (src->flags & VideoCore::ImageFlagBits::GpuModified);
    dst->flags &= ~VideoCore::ImageFlagBits::Dirty;
    dst->MarkGpuWritten();
}

void Runtime::CopyIntoRows(VideoCore::Image* src, VideoCore::Image* dst, u32 dst_y) {
    VideoCore::WatchImage("copy_rows", *dst, 0, {});
    const vk::ImageCopy image_copy{
        .srcSubresource{.aspectMask = src->aspect_mask, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1},
        .dstSubresource{.aspectMask = dst->aspect_mask, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1},
        .dstOffset = {0, static_cast<s32>(dst_y), 0},
        .extent = {src->info.size.width, src->info.size.height, 1},
    };
    scheduler.EndRendering();
    bool needs_flush =
        Transit(src, vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferRead);
    needs_flush |= Transit(dst, vk::ImageLayout::eTransferDstOptimal,
                           vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite);
    if (needs_flush) {
        FlushBarriers();
    }
    scheduler.Record([src_image = src->GetImage(), dst_image = dst->GetImage(),
                      image_copy](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyImage(src_image, vk::ImageLayout::eTransferSrcOptimal, dst_image,
                         vk::ImageLayout::eTransferDstOptimal, image_copy);
    });
    dst->flags |= VideoCore::ImageFlagBits::GpuModified;
    dst->MarkGpuWritten();
}

void Runtime::DumpImage(VideoCore::Image* image, const std::string& path) {
    const u32 w = image->info.size.width, h = image->info.size.height;
    const u32 d = image->info.props.is_volume ? std::max(image->info.size.depth, 1u) : 1u;
    // A depth image is dumped as its depth aspect alone (a copy names one aspect): 4 bytes a texel (D32, D24
    // in the low 24 bits), 2 for D16.
    const bool depth = bool(image->aspect_mask & vk::ImageAspectFlagBits::eDepth);
    const vk::ImageAspectFlags aspect = depth ? vk::ImageAspectFlags{vk::ImageAspectFlagBits::eDepth}
                                              : image->aspect_mask;
    const u32 texel = depth ? (image->info.pixel_format == vk::Format::eD16Unorm ||
                                       image->info.pixel_format == vk::Format::eD16UnormS8Uint
                                   ? 2u
                                   : 4u)
                            : std::max(image->info.num_bits / 8, 1u);
    const VkDeviceSize size = VkDeviceSize(w) * h * d * texel;
    const VkBufferCreateInfo buffer_ci{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                       .size = size,
                                       .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    const VmaAllocationCreateInfo alloc_ci{
        .flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST};
    VkBuffer buffer{};
    VmaAllocation allocation{};
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(instance.GetAllocator(), &buffer_ci, &alloc_ci, &buffer, &allocation,
                        &info) != VK_SUCCESS) {
        return;
    }
    scheduler.EndRendering();
    if (Transit(image, vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferRead)) {
        FlushBarriers();
    }
    scheduler.Record([src = image->GetImage(), aspect, buffer, w,
                      h, d](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyImageToBuffer(src, vk::ImageLayout::eTransferSrcOptimal, buffer,
                                 vk::BufferImageCopy{.imageSubresource = {aspect, 0, 0, 1},
                                                     .imageExtent = {w, h, d}});
    });
    scheduler.DeferPriorityOperation([allocator = instance.GetAllocator(), buffer, allocation, info,
                                      size, path] {
        vmaInvalidateAllocation(allocator, allocation, 0, VK_WHOLE_SIZE);
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fwrite(info.pMappedData, 1, size, f);
            std::fclose(f);
        }
        vmaDestroyBuffer(allocator, buffer, allocation);
    });
}

void Runtime::DumpBuffer(const VideoCore::Buffer* src, u64 offset, u64 size,
                         const std::string& path) {
    // lbppc-intel: out of the sparse arena through the compute copy (see CopyBuffer), unless
    // LBPPC_DUMP_TRANSFER=1 (to compare both ways).
    static const bool dump_transfer = std::getenv("LBPPC_DUMP_TRANSFER") != nullptr;
    if (!dump_transfer && src->mem_type == VideoCore::MemoryType::Sparse &&
        instance.GetDriverID() == vk::DriverId::eIntelProprietaryWindows && !((offset | size) & 3)) {
        auto tmp = std::make_shared<VideoCore::Buffer>(instance, 0, size,
                                                       VideoCore::MemoryType::HostCached, "dump");
        scheduler.EndRendering();
        const vk::BufferCopy region{offset, 0, size};
        if (CopyBufferCompute(src, tmp.get(), std::span{&region, 1})) {
            FlushBarriers();
            scheduler.Record([](vk::CommandBuffer cmdbuf) {
                const vk::MemoryBarrier2 after{
                    .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
                    .srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
                    .dstStageMask = vk::PipelineStageFlagBits2::eHost,
                    .dstAccessMask = vk::AccessFlagBits2::eHostRead,
                };
                cmdbuf.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &after});
            });
            scheduler.DeferPriorityOperation([tmp, size, path] {
                tmp->Invalidate(0, size);
                if (FILE* f = std::fopen(path.c_str(), "wb")) {
                    std::fwrite(tmp->mapped_data.data(), 1, size, f);
                    std::fclose(f);
                }
            });
            return;
        }
    }
    const VkBufferCreateInfo buffer_ci{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                       .size = size,
                                       .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    const VmaAllocationCreateInfo alloc_ci{
        .flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST};
    VkBuffer buffer{};
    VmaAllocation allocation{};
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(instance.GetAllocator(), &buffer_ci, &alloc_ci, &buffer, &allocation,
                        &info) != VK_SUCCESS) {
        return;
    }
    scheduler.EndRendering();
    FlushBarriers();
    scheduler.Record([src = src->Handle(), buffer, offset, size](vk::CommandBuffer cmdbuf) {
        const vk::MemoryBarrier2 before{
            .srcStageMask = vk::PipelineStageFlagBits2::eAllCommands,
            .srcAccessMask = vk::AccessFlagBits2::eMemoryWrite,
            .dstStageMask = vk::PipelineStageFlagBits2::eCopy,
            .dstAccessMask = vk::AccessFlagBits2::eTransferRead,
        };
        cmdbuf.pipelineBarrier2({.memoryBarrierCount = 1, .pMemoryBarriers = &before});
        cmdbuf.copyBuffer(src, buffer, vk::BufferCopy{offset, 0, size});
    });
    scheduler.DeferPriorityOperation([allocator = instance.GetAllocator(), buffer, allocation, info,
                                      size, path] {
        vmaInvalidateAllocation(allocator, allocation, 0, VK_WHOLE_SIZE);
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fwrite(info.pMappedData, 1, size, f);
            std::fclose(f);
        }
        vmaDestroyBuffer(allocator, buffer, allocation);
    });
}

void Runtime::CopyColorAndDepth(VideoCore::Image* src, VideoCore::Image* dst) {
    VideoCore::WatchImage("copy_color", *dst, 0, {});
    if (src->info.num_samples == 1 && dst->info.num_samples == 1) {
        if ((instance.IsMaintenance8Supported() ||
             src->info.props.is_depth == dst->info.props.is_depth) &&
            src->aspect_mask == dst->aspect_mask) {
            CopyImage(src, dst);
        } else {
            // Perform depth from/to color copy using the intermediate copy buffer.
            // lbp3: at least the bytes of the larger image (a fixed 128 MiB could be overrun).
            // bbport: sized for these images (one level of the source; an image's allocation
            // is at least that) instead of 128 MiB, which then stayed in VRAM for a minute.
            const auto image_bytes = [this](const VideoCore::Image& image) {
                const vk::BufferImageCopy copy{
                    .imageSubresource{.aspectMask = image.aspect_mask &
                                                    ~vk::ImageAspectFlagBits::eStencil,
                                      .layerCount = image.info.resources.layers},
                    .imageExtent = {image.info.size.width, image.info.size.height,
                                    image.info.size.depth},
                };
                return u64{BufferImageCopySize(copy, HostFormat(image))};
            };
            const u64 copy_bytes = Common::AlignUp(
                std::max<u64>({src->GetHostImageSize(), dst->GetHostImageSize(), image_bytes(*src),
                               image_bytes(*dst)}),
                1_MB);
            const auto copy_ref =
                staging_pool.Request(copy_bytes, VideoCore::MemoryType::DeviceLocal,
                                     instance.StorageMinAlignment());
            CopyImageWithBuffer(src, dst, copy_ref.buffer, copy_ref.offset);
        }
    } else if (src->info.num_samples == 1 && dst->info.num_samples > 1 &&
               dst->info.props.is_depth) {
        // Perform a rendering pass to transfer the channels of source as samples in dest.
        bool needs_flush =
            Transit(src, vk::ImageLayout::eShaderReadOnlyOptimal,
                    vk::PipelineStageFlagBits2::eFragmentShader, vk::AccessFlagBits2::eShaderRead);
        needs_flush |= Transit(dst, vk::ImageLayout::eDepthStencilAttachmentOptimal,
                               vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                                   vk::PipelineStageFlagBits2::eLateFragmentTests,
                               vk::AccessFlagBits2::eDepthStencilAttachmentWrite);
        if (needs_flush) {
            FlushBarriers();
        }

        blit_helper->ReinterpretColorAsMsDepth(
            dst->info.size.width, dst->info.size.height, dst->info.num_samples,
            src->info.pixel_format, dst->info.pixel_format, src->GetImage(), dst->GetImage());
    } else {
        LOG_WARNING(Render_Vulkan, "Unimplemented depth overlap copy");
    }
}

void Runtime::CopyDepthStencil(VideoCore::Image* src, VideoCore::Image* dst,
                               const VideoCore::SubresourceRange& sub_range) {
    VideoCore::WatchImage("copy_ds", *dst, 0, {});
    scheduler.EndRendering();

    bool needs_flush =
        Transit(src, vk::ImageLayout::eTransferSrcOptimal, vk::PipelineStageFlagBits2::eCopy,
                vk::AccessFlagBits2::eTransferRead);
    needs_flush |= Transit(dst, vk::ImageLayout::eTransferDstOptimal,
                           vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite);
    if (needs_flush) {
        FlushBarriers();
    }

    const auto aspect_mask = src->aspect_mask & dst->aspect_mask;

    const vk::ImageCopy region = {
        .srcSubresource{
            .aspectMask = aspect_mask,
            .mipLevel = 0,
            .baseArrayLayer = sub_range.base.layer,
            .layerCount = sub_range.extent.layers,
        },
        .srcOffset = {0, 0, 0},
        .dstSubresource{
            .aspectMask = aspect_mask,
            .mipLevel = 0,
            .baseArrayLayer = sub_range.base.layer,
            .layerCount = sub_range.extent.layers,
        },
        .dstOffset = {0, 0, 0},
        .extent = {dst->info.size.width, dst->info.size.height, 1},
    };

    scheduler.Record([src_image = src->GetImage(), dst_image = dst->GetImage(),
                      region](vk::CommandBuffer cmdbuf) {
        cmdbuf.copyImage(src_image, vk::ImageLayout::eTransferSrcOptimal, dst_image,
                         vk::ImageLayout::eTransferDstOptimal, region);
    });

    dst->flags |= VideoCore::ImageFlagBits::GpuModified;
    dst->flags &= ~VideoCore::ImageFlagBits::Dirty;
    dst->MarkGpuWritten();
}

void Runtime::CopyStencilToColor(VideoCore::Image* src, VideoCore::Image* dst, u32 pack) {
    bool needs_flush =
        Transit(src, vk::ImageLayout::eDepthStencilReadOnlyOptimal,
                vk::PipelineStageFlagBits2::eFragmentShader, vk::AccessFlagBits2::eShaderRead);
    needs_flush |= Transit(dst, vk::ImageLayout::eColorAttachmentOptimal,
                           vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                           vk::AccessFlagBits2::eColorAttachmentWrite);
    if (needs_flush) {
        FlushBarriers();
    }
    blit_helper->CopyStencilToColor(*src, *dst, pack);
}

void Runtime::ResolveImage(VideoCore::Image* src, VideoCore::Image* dst,
                           const VideoCore::SubresourceRange& src_range,
                           const VideoCore::SubresourceRange& dst_range) {
    VideoCore::WatchImage("resolve", *dst, 0, {});
    SetBackingSamples(dst, 1, false);
    scheduler.EndRendering();

    const bool needs_resolve = src->backing->num_samples != 1;
    const auto dst_stage =
        needs_resolve ? vk::PipelineStageFlagBits2::eResolve : vk::PipelineStageFlagBits2::eCopy;

    bool needs_flush = Transit(src, vk::ImageLayout::eTransferSrcOptimal, dst_stage,
                               vk::AccessFlagBits2::eTransferRead);
    needs_flush |= Transit(dst, vk::ImageLayout::eTransferDstOptimal, dst_stage,
                           vk::AccessFlagBits2::eTransferWrite);
    if (needs_flush) {
        FlushBarriers();
    }

    const auto [src_layers, dst_layers] = SanitizeCopyLayers(src->info, dst->info, 1);
    if (!needs_resolve) {
        const vk::ImageCopy region = {
            .srcSubresource{
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = src_range.base.layer,
                .layerCount = src_layers,
            },
            .srcOffset = {0, 0, 0},
            .dstSubresource{
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = dst_range.base.layer,
                .layerCount = dst_layers,
            },
            .dstOffset = {0, 0, 0},
            .extent = {src->info.size.width, src->info.size.height, 1},
        };
        scheduler.Record([src_image = src->GetImage(), dst_image = dst->GetImage(),
                          region](vk::CommandBuffer cmdbuf) {
            cmdbuf.copyImage(src_image, vk::ImageLayout::eTransferSrcOptimal, dst_image,
                             vk::ImageLayout::eTransferDstOptimal, region);
        });
    } else {
        const vk::ImageResolve region = {
            .srcSubresource{
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = src_range.base.layer,
                .layerCount = src_layers,
            },
            .srcOffset = {0, 0, 0},
            .dstSubresource{
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = dst_range.base.layer,
                .layerCount = dst_layers,
            },
            .dstOffset = {0, 0, 0},
            .extent = {src->info.size.width, src->info.size.height, 1},
        };
        scheduler.Record([src_image = src->GetImage(), dst_image = dst->GetImage(),
                          region](vk::CommandBuffer cmdbuf) {
            cmdbuf.resolveImage(src_image, vk::ImageLayout::eTransferSrcOptimal, dst_image,
                                vk::ImageLayout::eTransferDstOptimal, region);
        });
    }

    dst->flags |= VideoCore::ImageFlagBits::GpuModified;
    dst->flags &= ~VideoCore::ImageFlagBits::Dirty;
    dst->MarkGpuWritten();
}

void Runtime::ClearImage(VideoCore::Image* dst, const VideoCore::SubresourceRange& range_in,
                         const vk::ClearValue& clear_value) {
    VideoCore::WatchImage("clear", *dst, 0, {});
    scheduler.EndRendering();
    // lbp3 F44: slices of a 3D image are depth, not layers (2D array views of volumes).
    VideoCore::SubresourceRange range = range_in;
    if (dst->info.type == AmdGpu::ImageType::Color3D &&
        (range.base.layer != 0 || range.extent.layers != dst->info.resources.layers)) {
        static std::atomic<u32> reported{0};
        if (reported.fetch_add(1, std::memory_order_relaxed) < 4) {
            std::printf("GPU: clear of slices %u+%u of a 3D image %#llx clears the volume\n",
                        range.base.layer, range.extent.layers,
                        static_cast<unsigned long long>(dst->info.guest_address));
        }
        range.base.layer = 0;
        range.extent.layers = dst->info.resources.layers;
    }

    const bool needs_flush =
        Transit(dst, vk::ImageLayout::eTransferDstOptimal, vk::PipelineStageFlagBits2::eClear,
                vk::AccessFlagBits2::eTransferWrite, range);
    if (needs_flush) {
        FlushBarriers();
    }

    const bool depth = dst->info.props.is_depth; // lbp3 (F36): depth aspect only, stencil kept
    const vk::ImageSubresourceRange vk_range = {
        .aspectMask = depth ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor,
        .baseMipLevel = range.base.level,
        .levelCount = range.extent.levels,
        .baseArrayLayer = range.base.layer,
        .layerCount = range.extent.layers,
    };
    if (depth) {
        scheduler.Record([image = dst->GetImage(), value = clear_value.depthStencil,
                          vk_range](vk::CommandBuffer cmdbuf) {
            cmdbuf.clearDepthStencilImage(image, vk::ImageLayout::eTransferDstOptimal, value,
                                          vk_range);
        });
    } else {
        scheduler.Record([image = dst->GetImage(), color = clear_value.color,
                          vk_range](vk::CommandBuffer cmdbuf) {
            cmdbuf.clearColorImage(image, vk::ImageLayout::eTransferDstOptimal, color, vk_range);
        });
    }

    dst->flags |= VideoCore::ImageFlagBits::GpuModified;
    dst->flags &= ~VideoCore::ImageFlagBits::Dirty;
    dst->MarkGpuWritten();
}

bool Runtime::FillBufferCompute(const VideoCore::Buffer* dst, u64 offset, u64 size, u32 value) {
    if ((offset | size) & 3 || size == 0) {
        return false;
    }
    const auto device = instance.GetDevice();
    if (!fill_words_pipeline) {
        const vk::DescriptorSetLayoutBinding binding{
            .binding = 0, .descriptorType = vk::DescriptorType::eStorageBuffer,
            .descriptorCount = 1, .stageFlags = vk::ShaderStageFlagBits::eCompute};
        fill_words_desc_layout = Check(device.createDescriptorSetLayoutUnique({
            .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
            .bindingCount = 1,
            .pBindings = &binding,
        }));
        const vk::PushConstantRange push_range{
            .stageFlags = vk::ShaderStageFlagBits::eCompute, .offset = 0, .size = 12};
        const vk::DescriptorSetLayout set_layout = *fill_words_desc_layout;
        fill_words_pipeline_layout = Check(device.createPipelineLayoutUnique({
            .setLayoutCount = 1,
            .pSetLayouts = &set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push_range,
        }));
        const auto module = CompileSPV(FILL_WORDS_COMP, device);
        auto [result, pipeline] = device.createComputePipelineUnique(
            VK_NULL_HANDLE, vk::ComputePipelineCreateInfo{
                                .stage = {.stage = vk::ShaderStageFlagBits::eCompute,
                                          .module = module,
                                          .pName = "main"},
                                .layout = *fill_words_pipeline_layout,
                            });
        device.destroyShaderModule(module);
        if (result != vk::Result::eSuccess) {
            return false;
        }
        fill_words_pipeline = std::move(pipeline);
    }
    scheduler.EndRendering();
    if (IsBufferAccessed(dst, offset, size, true)) {
        FlushBarriers();
    }
    const u64 align = std::max<u64>(instance.StorageMinAlignment(), 4);
    struct Job {
        vk::DescriptorBufferInfo dst_info;
        std::array<u32, 3> params;
        u32 groups_x, groups_y;
    };
    std::vector<Job> jobs;
    constexpr u64 MaxWords = 64ull << 20;
    for (u64 done = 0; done < size;) {
        const u64 bytes = std::min<u64>(size - done, MaxWords * 4);
        const u64 d = offset + done;
        const u64 d_base = Common::AlignDown(d, align);
        const u32 words = u32(bytes / 4);
        const u32 groups = (words + 63) / 64;
        jobs.push_back({
            .dst_info = {dst->Handle(), d_base, (d - d_base) + bytes},
            .params = {words, u32((d - d_base) / 4), value},
            .groups_x = std::min<u32>(groups, 65535u),
            .groups_y = (groups + 65534u) / 65535u,
        });
        done += bytes;
    }
    scheduler.Record([jobs = std::move(jobs), pipeline = *fill_words_pipeline,
                      layout = *fill_words_pipeline_layout](vk::CommandBuffer cmdbuf) {
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
        for (const auto& job : jobs) {
            const vk::WriteDescriptorSet write{.dstBinding = 0, .descriptorCount = 1,
                                               .descriptorType = vk::DescriptorType::eStorageBuffer,
                                               .pBufferInfo = &job.dst_info};
            cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, layout, 0, write);
            cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eCompute, 0, 12,
                                 job.params.data());
            cmdbuf.dispatch(job.groups_x, job.groups_y, 1);
        }
    });
    AccessBuffer(dst, offset, size, vk::PipelineStageFlagBits2::eComputeShader,
                 vk::AccessFlagBits2::eShaderStorageWrite);
    return true;
}

bool Runtime::FillImageMasked(VideoCore::Image* image, u32 mask, u32 value) {
    const auto& info = image->info;
    if (info.num_bits != 32 || info.props.is_depth || info.props.is_block ||
        info.props.is_volume || info.num_samples != 1 || info.resources.levels != 1 ||
        !(image->usage_flags & vk::ImageUsageFlagBits::eStorage)) {
        return false;
    }
    const auto device = instance.GetDevice();
    if (!fill_pipeline) {
        const vk::DescriptorSetLayoutBinding binding{
            .binding = 0, .descriptorType = vk::DescriptorType::eStorageImage,
            .descriptorCount = 1, .stageFlags = vk::ShaderStageFlagBits::eCompute};
        fill_desc_layout = Check(device.createDescriptorSetLayoutUnique({
            .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
            .bindingCount = 1,
            .pBindings = &binding,
        }));
        const vk::PushConstantRange push_range{
            .stageFlags = vk::ShaderStageFlagBits::eCompute, .offset = 0, .size = 16};
        const vk::DescriptorSetLayout set_layout = *fill_desc_layout;
        fill_pipeline_layout = Check(device.createPipelineLayoutUnique({
            .setLayoutCount = 1,
            .pSetLayouts = &set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push_range,
        }));
        const auto module = CompileSPV(MASKED_FILL_COMP, device);
        auto [result, pipeline] = device.createComputePipelineUnique(
            VK_NULL_HANDLE, vk::ComputePipelineCreateInfo{
                                .stage = {.stage = vk::ShaderStageFlagBits::eCompute,
                                          .module = module,
                                          .pName = "main"},
                                .layout = *fill_pipeline_layout,
                            });
        device.destroyShaderModule(module);
        if (result != vk::Result::eSuccess) {
            return false;
        }
        fill_pipeline = std::move(pipeline);
    }
    const u32 layers = std::max(info.resources.layers, 1u);
    const vk::ImageViewUsageCreateInfo view_usage{.usage = vk::ImageUsageFlagBits::eStorage};
    auto [res, view] = device.createImageView({
        .pNext = &view_usage,
        .image = image->GetImage(),
        .viewType = vk::ImageViewType::e2DArray,
        .format = vk::Format::eR32Uint,
        .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor,
                             .baseMipLevel = 0,
                             .levelCount = 1,
                             .baseArrayLayer = 0,
                             .layerCount = layers},
    });
    if (res != vk::Result::eSuccess) {
        return false;
    }
    scheduler.EndRendering();
    if (Transit(image, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite)) {
        FlushBarriers();
    }
    const std::array<u32, 4> params{mask, value, info.size.width, info.size.height};
    scheduler.Record([view, params, layers, pipeline = *fill_pipeline,
                      layout = *fill_pipeline_layout](vk::CommandBuffer cmdbuf) {
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
        const vk::DescriptorImageInfo image_info{.imageView = view,
                                                 .imageLayout = vk::ImageLayout::eGeneral};
        const vk::WriteDescriptorSet write{.dstBinding = 0, .descriptorCount = 1,
                                           .descriptorType = vk::DescriptorType::eStorageImage,
                                           .pImageInfo = &image_info};
        cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, layout, 0, write);
        cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eCompute, 0, 16, params.data());
        cmdbuf.dispatch((params[2] + 7) / 8, (params[3] + 7) / 8, layers);
    });
    scheduler.DeferOperation([device, view] { device.destroyImageView(view); });
    image->flags |= VideoCore::ImageFlagBits::GpuModified;
    image->flags &= ~VideoCore::ImageFlagBits::Dirty;
    image->MarkGpuWritten();
    return true;
}

void Runtime::MaskFillImage(VideoCore::Image* dst, u32 mask, u32 value) {
    scheduler.EndRendering();
    const vk::Device device = instance.GetDevice();
    if (!mask_fill_pipeline) {
        const vk::DescriptorSetLayoutBinding binding{
            .binding = 0,
            .descriptorType = vk::DescriptorType::eStorageImage,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eCompute,
        };
        auto set_layout = device.createDescriptorSetLayoutUnique({
            .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
            .bindingCount = 1,
            .pBindings = &binding,
        });
        ASSERT(set_layout.result == vk::Result::eSuccess);
        mask_fill_set_layout = std::move(set_layout.value);
        const vk::PushConstantRange push{.stageFlags = vk::ShaderStageFlagBits::eCompute,
                                         .offset = 0,
                                         .size = 4 * sizeof(u32)};
        auto layout = device.createPipelineLayoutUnique({
            .setLayoutCount = 1,
            .pSetLayouts = &*mask_fill_set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push,
        });
        ASSERT(layout.result == vk::Result::eSuccess);
        mask_fill_layout = std::move(layout.value);
        const vk::ShaderModule module = CompileSPV(MASK_FILL_COMP, device);
        auto pipeline = device.createComputePipelineUnique(
            {}, vk::ComputePipelineCreateInfo{
                    .stage = {.stage = vk::ShaderStageFlagBits::eCompute,
                              .module = module,
                              .pName = "main"},
                    .layout = *mask_fill_layout,
                });
        device.destroyShaderModule(module);
        ASSERT(pipeline.result == vk::Result::eSuccess);
        mask_fill_pipeline = std::move(pipeline.value);
    }
    const TransferMark mark{*this, "mask fill", *dst};
    VideoCore::ImageViewInfo view_info{};
    view_info.type = AmdGpu::ImageType::Color2D;
    view_info.format = vk::Format::eR32Uint;
    view_info.range = {.base = {.level = 0, .layer = 0}, .extent = {.levels = 1, .layers = 1}};
    view_info.is_storage = true;
    const vk::ImageView view = *dst->FindView(view_info, false).image_view;
    const VideoCore::SubresourceRange range = view_info.range;
    if (Transit(dst, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
                range)) {
        FlushBarriers();
    }
    const vk::Extent3D extent = dst->backing->image.image_ci.extent;
    const std::array<u32, 4> push{extent.width, extent.height, mask, value};
    scheduler.Record([pipeline = *mask_fill_pipeline, layout = *mask_fill_layout, view,
                      push](vk::CommandBuffer cmdbuf) {
        const vk::DescriptorImageInfo image_info{.imageView = view,
                                                 .imageLayout = vk::ImageLayout::eGeneral};
        const vk::WriteDescriptorSet write{.dstBinding = 0,
                                           .descriptorCount = 1,
                                           .descriptorType = vk::DescriptorType::eStorageImage,
                                           .pImageInfo = &image_info};
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
        cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, layout, 0, write);
        cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push),
                             push.data());
        cmdbuf.dispatch((push[0] + 7) / 8, (push[1] + 7) / 8, 1);
    });
    dst->flags |= VideoCore::ImageFlagBits::GpuModified;
    dst->flags &= ~VideoCore::ImageFlagBits::Dirty;
}

// lbp3: F96 BLOOMTICK, see the call in Rasterizer::DrawRecord.
void Runtime::BloomHold(VideoCore::Image* image, bool store) {
    const vk::ImageCreateInfo& ci = image->backing->image.image_ci;
    if (!bloom_hold_image.image || bloom_hold_image.image_ci.extent != ci.extent ||
        bloom_hold_image.image_ci.format != ci.format) {
        if (bloom_hold_image.image) {
            bloom_hold_retired.push_back(std::move(bloom_hold_image)); // may still be in flight
        }
        bloom_hold_image = VideoCore::UniqueImage{instance.GetDevice(), instance.GetAllocator()};
        vk::ImageCreateInfo hold_ci{};
        hold_ci.imageType = vk::ImageType::e2D;
        hold_ci.format = ci.format;
        hold_ci.extent = ci.extent;
        hold_ci.mipLevels = 1;
        hold_ci.arrayLayers = 1;
        hold_ci.samples = vk::SampleCountFlagBits::e1;
        hold_ci.tiling = vk::ImageTiling::eOptimal;
        hold_ci.usage = vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst;
        hold_ci.initialLayout = vk::ImageLayout::eUndefined;
        bloom_hold_image.Create(hold_ci);
        bloom_hold_layout = vk::ImageLayout::eUndefined;
        store = true; // nothing to give back yet
    }
    scheduler.EndRendering();
    const VideoCore::SubresourceRange range{.base = {.level = 0, .layer = 0},
                                            .extent = {.levels = 1, .layers = 1}};
    const vk::ImageLayout image_layout =
        store ? vk::ImageLayout::eTransferSrcOptimal : vk::ImageLayout::eTransferDstOptimal;
    const vk::ImageLayout hold_layout =
        store ? vk::ImageLayout::eTransferDstOptimal : vk::ImageLayout::eTransferSrcOptimal;
    if (Transit(image, image_layout, vk::PipelineStageFlagBits2::eCopy,
                store ? vk::AccessFlagBits2::eTransferRead : vk::AccessFlagBits2::eTransferWrite,
                range)) {
        FlushBarriers();
    }
    const vk::ImageSubresourceLayers layers{.aspectMask = vk::ImageAspectFlagBits::eColor,
                                            .mipLevel = 0,
                                            .baseArrayLayer = 0,
                                            .layerCount = 1};
    const vk::ImageCopy copy{.srcSubresource = layers,
                             .srcOffset = {0, 0, 0},
                             .dstSubresource = layers,
                             .dstOffset = {0, 0, 0},
                             .extent = ci.extent};
    scheduler.Record([live = image->GetImage(), hold = vk::Image{bloom_hold_image.image},
                      old_layout = bloom_hold_layout, hold_layout, store,
                      copy](vk::CommandBuffer cmdbuf) {
        const vk::ImageMemoryBarrier2 barrier{
            .srcStageMask = vk::PipelineStageFlagBits2::eCopy,
            .srcAccessMask = vk::AccessFlagBits2::eTransferRead | vk::AccessFlagBits2::eTransferWrite,
            .dstStageMask = vk::PipelineStageFlagBits2::eCopy,
            .dstAccessMask = vk::AccessFlagBits2::eTransferRead | vk::AccessFlagBits2::eTransferWrite,
            .oldLayout = old_layout,
            .newLayout = hold_layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = hold,
            .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor,
                                 .baseMipLevel = 0,
                                 .levelCount = 1,
                                 .baseArrayLayer = 0,
                                 .layerCount = 1},
        };
        cmdbuf.pipelineBarrier2(vk::DependencyInfo{.imageMemoryBarrierCount = 1,
                                                   .pImageMemoryBarriers = &barrier});
        if (store) {
            cmdbuf.copyImage(live, vk::ImageLayout::eTransferSrcOptimal, hold,
                             vk::ImageLayout::eTransferDstOptimal, copy);
        } else {
            cmdbuf.copyImage(hold, vk::ImageLayout::eTransferSrcOptimal, live,
                             vk::ImageLayout::eTransferDstOptimal, copy);
        }
    });
    bloom_hold_layout = hold_layout;
}

void Runtime::SetBackingSamples(VideoCore::Image* image, u32 num_samples, bool copy_backing) {
    BeforeImageAccess();
    auto& backing = image->backing;
    auto& backing_images = image->backing_images;
    const auto& info = image->info;
    if (!backing || backing->num_samples == num_samples) {
        return;
    }
    ASSERT_MSG(!image->info.props.is_depth, "Swapping samples is only valid for color images");
    // intel debug: sample count swaps of color images (forced to the depth's count on GPUs
    // without mixed-sample attachments); the first 40 and then every 500th.
    {
        static u32 swaps = 0;
        ++swaps;
        if (swaps <= 40 || swaps % 500 == 0) {
            std::printf("Backing swap #%u: image %#llx %ux%u samples %u -> %u, copy %d\n", swaps,
                        (unsigned long long)info.guest_address, info.size.width, info.size.height,
                        backing->num_samples, num_samples, int(copy_backing));
        }
    }
    VideoCore::Image::BackingImage* new_backing;
    auto it = std::ranges::find(backing_images, num_samples,
                                &VideoCore::Image::BackingImage::num_samples);
    if (it == backing_images.end()) {
        auto new_image_ci = backing->image.image_ci;
        new_image_ci.samples = LiverpoolToVK::NumSamples(num_samples, image->supported_samples);

        new_backing = &backing_images.emplace_back();
        new_backing->num_samples = num_samples;
        new_backing->image = VideoCore::UniqueImage{instance.GetDevice(), instance.GetAllocator()};
        new_backing->image.Create(new_image_ci);

        Vulkan::SetObjectName(instance.GetDevice(), new_backing->image.image,
                              "Image {}x{}x{} {} {} {:#x}:{:#x} L:{} M:{} S:{} (backing)",
                              info.size.width, info.size.height, info.size.depth,
                              AmdGpu::NameOf(info.tile_mode), vk::to_string(info.pixel_format),
                              info.guest_address, info.guest_size, info.resources.layers,
                              info.resources.levels, num_samples);
    } else {
        new_backing = std::addressof(*it);
    }

    if (copy_backing) {
        scheduler.EndRendering();
        ASSERT(image->info.resources.levels == 1 && image->info.resources.layers == 1);

        // Transition current backing to shader read layout
        Transit(image, vk::ImageLayout::eShaderReadOnlyOptimal,
                vk::PipelineStageFlagBits2::eFragmentShader, vk::AccessFlagBits2::eShaderRead);

        // Transition dest backing to color attachment layout, not caring of previous contents
        constexpr auto dst_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
        constexpr auto dst_access =
            vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite;
        constexpr auto dst_layout = vk::ImageLayout::eColorAttachmentOptimal;
        image_barriers.push_back(vk::ImageMemoryBarrier2{
            .srcStageMask = vk::PipelineStageFlagBits2::eAllCommands,
            .srcAccessMask = vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite,
            .dstStageMask = dst_stage,
            .dstAccessMask = dst_access,
            .oldLayout = vk::ImageLayout::eUndefined,
            .newLayout = dst_layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = new_backing->image,
            .subresourceRange{
                .aspectMask = image->aspect_mask,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = image->info.resources.layers,
            },
        });
        FlushBarriers();

        // Copy between ms and non ms backing images
        blit_helper->CopyBetweenMsImages(
            info.size.width, info.size.height, new_backing->num_samples, info.pixel_format,
            backing->num_samples > 1, backing->image, new_backing->image);

        // Update current layout in tracker to new backings layout
        new_backing->state.layout = dst_layout;
        new_backing->state.access_mask = dst_access;
        new_backing->state.pl_stage = dst_stage;
    }

    backing = new_backing;
}

bool Runtime::IsBufferAccessed(const VideoCore::Buffer* handle, u64 offset, u64 size,
                               bool check_read_access) {
    const AddressRange range = {
        .resource = reinterpret_cast<u64>(handle),
        .range_start = offset,
        .range_end = offset + size - 1,
    };
    bool has_access = barrier_tracker.FindRange(range, Access::Write);
    if (check_read_access && !has_access) {
        has_access |= barrier_tracker.FindRange(range, Access::Read);
    }
    return has_access;
}

void Runtime::AccessBuffer(const VideoCore::Buffer* handle, u64 offset, u64 size,
                           vk::PipelineStageFlags2 src_stage, vk::AccessFlags2 src_access) {
    AddressRange range = {
        .resource = reinterpret_cast<u64>(handle),
        .range_start = offset,
        .range_end = offset + size - 1,
    };

    constexpr static vk::AccessFlags2 READ_MASK =
        vk::AccessFlagBits2::eIndexRead | vk::AccessFlagBits2::eVertexAttributeRead |
        vk::AccessFlagBits2::eUniformRead | vk::AccessFlagBits2::eShaderRead |
        vk::AccessFlagBits2::eColorAttachmentRead |
        vk::AccessFlagBits2::eDepthStencilAttachmentRead | vk::AccessFlagBits2::eTransferRead |
        vk::AccessFlagBits2::eMemoryRead;

    constexpr static vk::AccessFlags2 WRITE_MASK =
        vk::AccessFlagBits2::eShaderWrite | vk::AccessFlagBits2::eColorAttachmentWrite |
        vk::AccessFlagBits2::eDepthStencilAttachmentWrite | vk::AccessFlagBits2::eTransferWrite |
        vk::AccessFlagBits2::eMemoryWrite | vk::AccessFlagBits2::eTransformFeedbackWriteEXT;

    // lbp3: reads are tracked at 4 KiB granularity. Constant data comes from ring allocations
    // at a new offset every draw; rounded, they land in ranges already present and the
    // insert returns early instead of growing the tree until the next barrier flush.
    // Wider read ranges only add barriers, never drop one.
    if (!(src_access & WRITE_MASK) && !Lbp3Toggle::Disabled(Lbp3Toggle::CoarseReadTracking)) {
        range.range_start &= ~u64{0xFFF};
        range.range_end |= 0xFFF;
    }
    const auto insert = [&](Access access) {
        if (Lbp3Toggle::Disabled(Lbp3Toggle::AccessMemo)) {
            barrier_tracker.InsertRange(range, access);
            return;
        }
        u64 hash = range.resource ^ range.range_start * 0x9E3779B97F4A7C15ull ^
                   range.range_end << 13 ^ u64(access) << 61;
        hash = (hash ^ hash >> 31) * 0xFF51AFD7ED558CCDull;
        auto& memo = access_memo[(hash ^ hash >> 29) % access_memo.size()];
        if (memo.epoch == access_epoch && memo.resource == range.resource &&
            memo.start == range.range_start && memo.end == range.range_end &&
            memo.access == u32(access)) {
            return;
        }
        barrier_tracker.InsertRange(range, access);
        memo = {range.resource, range.range_start, range.range_end, access_epoch, u32(access)};
    };
    if (src_access & WRITE_MASK) {
        insert(Access::Write);
    }
    if (src_access & READ_MASK) {
        insert(Access::Read);
    }

    memory_barrier.srcStageMask |= src_stage;
    memory_barrier.srcAccessMask |= src_access & WRITE_MASK;
}

void Runtime::FlushBarriers() {
    BeforeImageAccess();
    vk::DependencyInfo dep_info{};

    if (memory_barrier.srcStageMask) {
        dep_info.pMemoryBarriers = &memory_barrier;
        dep_info.memoryBarrierCount = 1U;
    }
    if (!image_barriers.empty()) {
        dep_info.pImageMemoryBarriers = image_barriers.data();
        dep_info.imageMemoryBarrierCount = static_cast<u32>(image_barriers.size());
    }

    if (!dep_info.memoryBarrierCount && !dep_info.imageMemoryBarrierCount) {
        return;
    }

    scheduler.EndRendering();
    scheduler.Record([memory = memory_barrier, has_memory = dep_info.memoryBarrierCount != 0,
                      images = scheduler.RecordData(std::span<const vk::ImageMemoryBarrier2>(
                          image_barriers.data(), image_barriers.size()))](vk::CommandBuffer cmdbuf) {
        const vk::DependencyInfo info = {
            .memoryBarrierCount = has_memory ? 1U : 0U,
            .pMemoryBarriers = has_memory ? &memory : nullptr,
            .imageMemoryBarrierCount = static_cast<u32>(images.size()),
            .pImageMemoryBarriers = images.data(),
        };
        cmdbuf.pipelineBarrier2(info);
    });

    memory_barrier.srcStageMask = vk::PipelineStageFlagBits2::eNone;
    memory_barrier.srcAccessMask = vk::AccessFlagBits2::eNone;

    image_barriers.clear();
    barrier_tracker.Clear();
    ++access_epoch;
}

} // namespace Vulkan
