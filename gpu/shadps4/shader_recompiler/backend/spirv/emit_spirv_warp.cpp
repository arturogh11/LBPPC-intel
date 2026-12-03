// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "shader_recompiler/backend/spirv/emit_spirv_instructions.h"
#include "shader_recompiler/backend/spirv/spirv_emit_context.h"

namespace Shader::Backend::SPIRV {

Id SubgroupScope(EmitContext& ctx) {
    return ctx.ConstU32(static_cast<u32>(spv::Scope::Subgroup));
}

Id EmitWarpId(EmitContext& ctx) {
    UNREACHABLE();
}

Id EmitLaneId(EmitContext& ctx) {
    return ctx.OpLoad(ctx.U32[1], ctx.subgroup_local_invocation_id);
}

Id EmitQuadBroadcast(EmitContext& ctx, Id value, Id index) {
    // lbppc-intel: in pixel shaders, the value at quad lane `index` (0 top left, 1 top right,
    // 2 bottom left, 3 bottom right) rebuilt from coarse derivatives: what GCN shaders use it for
    // (lane differences as ddx/ddy), with the hardware's own derivatives.
    if (ctx.info.hw_stage == HwStage::Fragment && ctx.profile.needs_quad_broadcast_emulation &&
        ctx.frag_coord.value != 0) {
        const Id f32 = ctx.F32[1];
        const Id v = ctx.OpBitcast(f32, value);
        const Id ddx = ctx.OpDPdxCoarse(f32, v);
        const Id ddy = ctx.OpDPdyCoarse(f32, v);
        const Id coord = ctx.OpLoad(ctx.F32[4], ctx.frag_coord);
        // This lane's position in its quad (0 or 1 each way).
        const auto lane_pos = [&](u32 comp) {
            const Id c = ctx.OpConvertFToU(ctx.U32[1],
                                           ctx.OpFloor(f32, ctx.OpCompositeExtract(f32, coord, comp)));
            return ctx.OpConvertUToF(f32, ctx.OpBitwiseAnd(ctx.U32[1], c, ctx.ConstU32(1U)));
        };
        const Id self_x = lane_pos(0);
        const Id self_y = lane_pos(1);
        const Id want_x = ctx.OpConvertUToF(f32, ctx.OpBitwiseAnd(ctx.U32[1], index, ctx.ConstU32(1U)));
        const Id want_y = ctx.OpConvertUToF(
            f32, ctx.OpBitwiseAnd(ctx.U32[1], ctx.OpShiftRightLogical(ctx.U32[1], index, ctx.ConstU32(1U)),
                                  ctx.ConstU32(1U)));
        const Id dx = ctx.OpFMul(f32, ctx.OpFSub(f32, want_x, self_x), ddx);
        const Id dy = ctx.OpFMul(f32, ctx.OpFSub(f32, want_y, self_y), ddy);
        return ctx.OpBitcast(ctx.U32[1], ctx.OpFAdd(f32, v, ctx.OpFAdd(f32, dx, dy)));
    }
    return ctx.OpGroupNonUniformQuadBroadcast(ctx.U32[1], SubgroupScope(ctx), value, index);
}

Id EmitReadFirstLane(EmitContext& ctx, Id value) {
    return ctx.OpGroupNonUniformBroadcastFirst(ctx.U32[1], SubgroupScope(ctx), value);
}

Id EmitShuffle(EmitContext& ctx, Id value, Id index) {
    return ctx.OpGroupNonUniformShuffle(ctx.U32[1], SubgroupScope(ctx), value, index);
}

Id EmitShuffleXor(EmitContext& ctx, Id value, Id mask) {
    return ctx.OpGroupNonUniformShuffleXor(ctx.U32[1], SubgroupScope(ctx), value, mask);
}

Id EmitReadLane(EmitContext& ctx, Id value, Id lane) {
    return ctx.OpGroupNonUniformBroadcast(ctx.U32[1], SubgroupScope(ctx), value, lane);
}

Id EmitWriteLane(EmitContext& ctx, Id value, Id write_value, u32 lane) {
    // V_WRITELANE_B32 stores a scalar into one lane and leaves the others alone; compilers spill
    // SGPRs through it and restore them with V_READLANE_B32. There is no subgroup write-lane op,
    // so select the new value in the target lane and keep the old one elsewhere.
    const Id lane_id{ctx.OpLoad(ctx.U32[1], ctx.subgroup_local_invocation_id)};
    const Id is_target{ctx.OpIEqual(ctx.U1[1], lane_id, ctx.ConstU32(lane))};
    return ctx.OpSelect(ctx.U32[1], is_target, write_value, value);
}

Id EmitBallot(EmitContext& ctx, Id bit) {
    const Id ballot{ctx.OpGroupNonUniformBallot(ctx.U32[4], SubgroupScope(ctx), bit)};
    return ctx.OpBitcast(ctx.U64, ctx.OpVectorShuffle(ctx.U32[2], ballot, ballot, 0, 1));
}

Id EmitBallotFindLsb(EmitContext& ctx, Id mask) {
    const Id value{ctx.OpCompositeConstruct(ctx.U32[4], ctx.OpBitcast(ctx.U32[2], mask),
                                            ctx.u32_zero_value, ctx.u32_zero_value)};
    return ctx.OpGroupNonUniformBallotFindLSB(ctx.U32[1], SubgroupScope(ctx), value);
}

Id EmitInverseBallot(EmitContext& ctx, Id mask) {
    const Id value{ctx.OpCompositeConstruct(ctx.U32[4], ctx.OpBitcast(ctx.U32[2], mask),
                                            ctx.u32_zero_value, ctx.u32_zero_value)};
    return ctx.OpGroupNonUniformInverseBallot(ctx.U1[1], SubgroupScope(ctx), value);
}

Id EmitGroupAny(EmitContext& ctx, Id bit) {
    return ctx.OpGroupNonUniformAny(ctx.U1[1], SubgroupScope(ctx), bit);
}

} // namespace Shader::Backend::SPIRV
