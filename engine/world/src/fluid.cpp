// Fluid block ids and shared fluid rules (see dc/world/fluid.hpp).

#include "dc/world/fluid.hpp"

#include <string>

#include "dc/world/world.hpp"

namespace dc::world {
namespace {

const char* fluidName(Fluid f) {
    return f == Fluid::Lava ? "lava" : "water";
}

BlockDesc fluidDesc(Fluid f, const std::string& name, u8 level, bool source) {
    BlockDesc d = BlockDesc::uniform(name, fluidName(f));
    d.solid = false;
    d.opaque = false;
    d.hardness = -1.0f; // fluids cannot be mined; they are replaced
    d.lightEmission = f == Fluid::Lava ? u8{15} : u8{0};
    d.fluid = f;
    d.fluidLevel = level;
    d.fluidSource = source;
    return d;
}

FluidBlocks::Set makeSet(BlockRegistry* reg, const BlockRegistry& find, Fluid f) {
    FluidBlocks::Set s;
    s.flowing.fill(kInvalidBlock);
    const std::string base = fluidName(f);
    auto get = [&](const std::string& name, u8 level, bool source) {
        if (auto id = find.find(name))
            return *id;
        if (!reg)
            return kInvalidBlock;
        return reg->add(fluidDesc(f, name, level, source));
    };
    s.source = get(base, kFluidFull, true);
    s.falling = get(base + "_falling", kFluidFull, false);
    for (u8 l = 1; l <= maxFlow(f); ++l)
        s.flowing[l] = get(base + "_" + std::to_string(l), l, false);
    return s;
}

} // namespace

u8 maxFlow(Fluid f) {
    return f == Fluid::Lava ? kLavaMaxFlow : f == Fluid::Water ? kWaterMaxFlow : u8{0};
}

u32 flowTicks(Fluid f) {
    return f == Fluid::Lava ? kLavaFlowTicks : kWaterFlowTicks;
}

FluidBlocks registerFluidBlocks(BlockRegistry& registry) {
    FluidBlocks b;
    b.water = makeSet(&registry, registry, Fluid::Water);
    b.lava = makeSet(&registry, registry, Fluid::Lava);
    return b;
}

FluidBlocks findFluidBlocks(const BlockRegistry& registry) {
    FluidBlocks b;
    b.water = makeSet(nullptr, registry, Fluid::Water);
    b.lava = makeSet(nullptr, registry, Fluid::Lava);
    return b;
}

u8 fluidHeight8(const BlockInfo& info, bool sameFluidAbove) {
    if (info.fluid == Fluid::None)
        return 0;
    if (sameFluidAbove)
        return 8;
    if (info.fluidLevel >= kFluidFull)
        return 7; // a source or falling column: a little below the voxel top
    // Flowing: spread the levels over 1..6 eighths.
    const u32 maxL = maxFlow(info.fluid);
    return static_cast<u8>(1u + (static_cast<u32>(info.fluidLevel) * 5u + maxL - 1u) / maxL);
}

Fluid fluidAt(const World& world, ivec3 voxel) {
    if (!world.hasChunk(chunkOf(voxel)))
        return Fluid::None;
    return world.registry().info(world.getBlock(voxel)).fluid;
}

} // namespace dc::world
