// Fluids: block ids (world/fluid.hpp), the server flow sim (sim/src/fluid_sim),
// swimming (world/physics.hpp) and the fluid surface mesher.

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <set>
#include <tuple>
#include <vector>

#include "dc/creatures/catalog.hpp"
#include "dc/meshing/mesher.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/fluid.hpp"
#include "dc/world/light.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"
#include "fluid_sim.hpp"

using namespace dc;
using namespace dc::world;

namespace {

constexpr f32 kDt = 1.0f / 30.0f;

struct Blocks {
    BlockRegistry reg;
    CoreBlocks core;
    worldgen::WorldgenBlocks extra;
    FluidBlocks fluid;
    BlockId cobble = kInvalidBlock;
    Blocks() {
        core = registerCoreBlocks(reg);
        cobble = reg.add(BlockDesc::uniform("cobblestone", "cobblestone"));
        extra = worldgen::registerWorldgenBlocks(reg);
        fluid = findFluidBlocks(reg);
    }
};

// 4x4 chunks around the origin: stone below y = 0, air above.
struct Flat {
    Blocks b;
    World w{b.reg};
    sim::FluidSim sim{b.reg};
    std::vector<net::BlockEdit> edits;
    net::Tick tick = 0;
    Flat() {
        for (i32 z = -2; z < 2; ++z)
            for (i32 x = -2; x < 2; ++x) {
                w.insertChunk(ChunkCoord(x, -1, z), ChunkData(b.core.stone));
                w.insertChunk(ChunkCoord(x, 0, z), ChunkData(kAir));
                w.insertChunk(ChunkCoord(x, 1, z), ChunkData(kAir));
            }
    }
    void put(ivec3 v, BlockId id) {
        w.setBlock(v, id);
        sim.onBlockChanged(w, v, tick);
    }
    u32 run(u32 ticks, u32 budget = 100000) {
        u32 steps = 0;
        for (u32 i = 0; i < ticks; ++i)
            steps += sim.step(w, ++tick, budget, edits);
        return steps;
    }
    const BlockInfo& at(ivec3 v) const { return b.reg.info(w.getBlock(v)); }
};

} // namespace

TEST(Fluid, RegistersEveryLevelOnceAndReusesLava) {
    Blocks b;
    EXPECT_TRUE(b.fluid.valid());
    EXPECT_EQ(b.fluid.lava.source, b.extra.lava);
    EXPECT_EQ(b.fluid.water.source, b.extra.water);
    for (u8 l = 1; l <= kWaterMaxFlow; ++l) {
        const BlockInfo& i = b.reg.info(b.fluid.water.flowing[l]);
        EXPECT_EQ(i.fluid, Fluid::Water);
        EXPECT_EQ(i.fluidLevel, l);
        EXPECT_FALSE(i.fluidSource);
        EXPECT_FALSE(i.solid);
        EXPECT_TRUE(isPureFluid(i));
    }
    EXPECT_EQ(b.fluid.lava.flowing[kLavaMaxFlow + 1], kInvalidBlock);
    const BlockInfo& lava = b.reg.info(b.fluid.lava.source);
    EXPECT_EQ(lava.fluid, Fluid::Lava);
    EXPECT_TRUE(lava.fluidSource);
    EXPECT_FALSE(lava.opaque);
    // Registering again changes nothing.
    const usize n = b.reg.size();
    const FluidBlocks again = registerFluidBlocks(b.reg);
    EXPECT_EQ(b.reg.size(), n);
    EXPECT_EQ(again.water.falling, b.fluid.water.falling);
    // Seaweed is waterlogged: water for physics, but not a pure fluid.
    const BlockInfo& weed = b.reg.info(b.extra.seaweed);
    EXPECT_EQ(weed.fluid, Fluid::Water);
    EXPECT_FALSE(isPureFluid(weed));
}

TEST(Fluid, HeightsInEighths) {
    Blocks b;
    EXPECT_EQ(fluidHeight8(b.reg.info(b.fluid.water.source), false), 7);
    EXPECT_EQ(fluidHeight8(b.reg.info(b.fluid.water.source), true), 8);
    EXPECT_EQ(fluidHeight8(b.reg.info(b.fluid.water.flowing[7]), false), 6);
    EXPECT_EQ(fluidHeight8(b.reg.info(b.fluid.water.flowing[1]), false), 2);
    EXPECT_EQ(fluidHeight8(b.reg.info(b.core.stone), false), 0);
    for (u8 l = 1; l < kWaterMaxFlow; ++l)
        EXPECT_LE(fluidHeight8(b.reg.info(b.fluid.water.flowing[l]), false),
                  fluidHeight8(b.reg.info(b.fluid.water.flowing[l + 1]), false));
}

TEST(FluidSim, WaterSpreadsSevenOnFlatGroundThenStops) {
    Flat f;
    f.put({0, 0, 0}, f.b.fluid.water.source);
    f.run(200);
    EXPECT_EQ(f.sim.pending(), 0u) << "settled";
    // Level falls by one per voxel of Manhattan distance; nothing past 7.
    for (i32 d = 1; d <= 9; ++d) {
        const BlockInfo& i = f.at({d, 0, 0});
        if (d <= 7) {
            EXPECT_EQ(i.fluid, Fluid::Water) << d;
            EXPECT_EQ(i.fluidLevel, 8 - d) << d;
        } else {
            EXPECT_EQ(i.fluid, Fluid::None) << d;
        }
    }
    EXPECT_EQ(f.at({3, 0, 4}).fluidLevel, 1); // diagonal: Manhattan 7
    EXPECT_EQ(f.at({4, 0, 4}).fluid, Fluid::None);
    EXPECT_EQ(f.at({0, 1, 0}).fluid, Fluid::None); // never upward
}

TEST(FluidSim, RemovingTheSourceDrainsEverything) {
    Flat f;
    f.put({0, 0, 0}, f.b.fluid.water.source);
    f.run(200);
    f.put({0, 0, 0}, kAir);
    f.run(300);
    for (i32 x = -8; x <= 8; ++x)
        for (i32 z = -8; z <= 8; ++z)
            EXPECT_EQ(f.at({x, 0, z}).fluid, Fluid::None) << x << "," << z;
    EXPECT_EQ(f.sim.pending(), 0u);
}

TEST(FluidSim, FallsDownAShaftAsAFullColumn) {
    Flat f;
    for (i32 y = -10; y < 0; ++y)
        f.put({0, y, 0}, kAir); // shaft 10 deep
    f.put({0, 0, 0}, f.b.fluid.water.source);
    f.run(200);
    for (i32 y = -9; y < 0; ++y)
        EXPECT_EQ(f.w.getBlock({0, y, 0}), f.b.fluid.water.falling) << y;
    EXPECT_EQ(f.w.getBlock({0, -10, 0}), f.b.fluid.water.falling); // lands on the shaft floor...
    EXPECT_EQ(f.at({1, -10, 0}).fluid, Fluid::None);               // ...which is 1 wide: nowhere to spread
}

TEST(FluidSim, PrefersTheNearestDrop) {
    Flat f;
    f.put({3, -1, 0}, kAir); // a hole 3 voxels east
    f.put({0, 0, 0}, f.b.fluid.water.source);
    f.run(10); // the first spread step only
    // The first step went only toward the hole.
    EXPECT_EQ(f.at({1, 0, 0}).fluid, Fluid::Water);
    EXPECT_EQ(f.at({-1, 0, 0}).fluid, Fluid::None);
    EXPECT_EQ(f.at({0, 0, 1}).fluid, Fluid::None);
}

TEST(FluidSim, TwoSourcesMakeAThird) {
    Flat f;
    f.put({0, 0, 0}, f.b.fluid.water.source);
    f.put({2, 0, 0}, f.b.fluid.water.source);
    f.run(100);
    EXPECT_EQ(f.w.getBlock({1, 0, 0}), f.b.fluid.water.source);
    // Lava never does.
    Flat g;
    g.put({0, 0, 0}, g.b.fluid.lava.source);
    g.put({2, 0, 0}, g.b.fluid.lava.source);
    g.run(300);
    EXPECT_NE(g.w.getBlock({1, 0, 0}), g.b.fluid.lava.source);
    EXPECT_EQ(g.at({1, 0, 0}).fluid, Fluid::Lava);
}

TEST(FluidSim, LavaReachesThreeAndIsSlow) {
    Flat f;
    f.put({0, 0, 0}, f.b.fluid.lava.source);
    f.run(kLavaFlowTicks - 1);
    EXPECT_EQ(f.at({1, 0, 0}).fluid, Fluid::None) << "nothing before one lava step";
    f.run(400);
    EXPECT_EQ(f.at({3, 0, 0}).fluid, Fluid::Lava);
    EXPECT_EQ(f.at({4, 0, 0}).fluid, Fluid::None);
}

TEST(FluidSim, LavaAndWaterHarden) {
    {
        // A lava source touched by flowing water becomes obsidian.
        Flat f;
        f.put({0, 0, 0}, f.b.fluid.lava.source);
        f.put({2, 0, 0}, f.b.fluid.water.source);
        f.run(100);
        EXPECT_EQ(f.w.getBlock({0, 0, 0}), f.b.extra.obsidian);
    }
    {
        // Flowing lava running into water becomes cobblestone.
        Flat f;
        f.put({0, 0, 0}, f.b.fluid.lava.source);
        f.run(300); // lava out to x = 3
        ASSERT_EQ(f.w.getBlock({3, 0, 0}), f.b.fluid.lava.flowing[1]);
        f.put({5, 0, 0}, f.b.fluid.water.source);
        f.run(100);
        EXPECT_EQ(f.w.getBlock({3, 0, 0}), f.b.cobble);
        EXPECT_EQ(f.w.getBlock({0, 0, 0}), f.b.fluid.lava.source); // the wall of cobble keeps the source
    }
    {
        // Lava falling onto water turns the water to stone.
        Flat f;
        f.put({0, 0, 0}, f.b.fluid.water.source);
        f.put({1, 0, 0}, f.b.core.stone); // a wall so the water stays put long enough
        f.put({0, 1, 0}, f.b.fluid.lava.source);
        f.run(100);
        EXPECT_EQ(f.w.getBlock({0, 0, 0}), f.b.core.stone);
    }
}

TEST(FluidSim, StepsAreBudgetedAndDeterministic) {
    auto flood = [](u32 budget) {
        Flat f;
        for (i32 i = -6; i <= 6; i += 3)
            f.put({i, 0, i}, f.b.fluid.water.source);
        u32 maxPerTick = 0;
        for (int t = 0; t < 400; ++t) {
            const u32 s = f.sim.step(f.w, ++f.tick, budget, f.edits);
            maxPerTick = std::max(maxPerTick, s);
        }
        EXPECT_LE(maxPerTick, budget);
        std::map<std::tuple<i32, i32, i32>, BlockId> state;
        for (i32 x = -20; x <= 20; ++x)
            for (i32 z = -20; z <= 20; ++z)
                state[{x, 0, z}] = f.w.getBlock({x, 0, z});
        return std::make_pair(f.edits.size(), state);
    };
    const auto a = flood(100000);
    const auto b = flood(100000);
    EXPECT_EQ(a.first, b.first);
    EXPECT_EQ(a.second, b.second) << "same edits, same result";
    const auto slow = flood(16);
    EXPECT_EQ(slow.second, a.second) << "a small budget only delays the same steady state";
}

TEST(FluidSim, NewChunksWakeFluidNextToOpenSpace) {
    Blocks b;
    World w(b.reg);
    sim::FluidSim fs(b.reg);
    // A chunk of water with an air chunk beside it: the face cells must flow.
    w.insertChunk(ChunkCoord(0, 0, 0), ChunkData(b.fluid.water.source));
    w.insertChunk(ChunkCoord(0, -1, 0), ChunkData(b.core.stone));
    fs.onChunkLoaded(w, ChunkCoord(0, 0, 0), 0);
    EXPECT_EQ(fs.pending(), 0u) << "nothing open around it yet (unloaded neighbours do not count)";
    w.insertChunk(ChunkCoord(1, 0, 0), ChunkData(kAir));
    fs.onChunkLoaded(w, ChunkCoord(1, 0, 0), 0);
    EXPECT_EQ(fs.pending(), static_cast<usize>(kChunkArea)) << "the water chunk's +X face";
    fs.onChunkUnloaded(ChunkCoord(0, 0, 0));
    EXPECT_EQ(fs.pending(), 0u);
}

// ---- Swimming -----------------------------------------------------------------

namespace {

// Water fills y in [-8, -1] (surface at y = 0) over x < 0; land (stone up to
// y = 0, top face at y = 1) for x >= 0. Floor of the pool at y = -9.
struct Pool {
    bool solid(ivec3 v) const { return v.y <= -9 || (v.x >= 0 && v.y <= 0); }
    Fluid fluid(ivec3 v) const { return v.x < 0 && v.y >= -8 && v.y <= -1 ? fluidKind : Fluid::None; }
    Fluid fluidKind = Fluid::Water;
    SolidQuery sq() const {
        return [this](ivec3 v) { return solid(v); };
    }
    FluidQuery fq() const {
        return [this](ivec3 v) { return fluid(v); };
    }
};

MoveState swim(const Pool& p, MoveState s, const MoveInput& in, int steps) {
    for (int i = 0; i < steps; ++i)
        s = stepMovement(s, in, p.sq(), p.fq(), kDt);
    return s;
}

} // namespace

TEST(Swimming, PlayersFloatUpAndRestAtTheSurface) {
    Pool p;
    MoveState s;
    s.position = {-5.5f, -7.0f, 0.5f};
    s = swim(p, s, {}, 240); // 8 s: rises at floatSpeed from 7 m down
    // Settled with the surface (y = 0) at chest height: no bobbing at all.
    EXPECT_NEAR(s.position.y, -1.15f, 0.05f);
    f32 lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 90; ++i) {
        s = swim(p, s, {}, 1);
        lo = std::min(lo, s.position.y);
        hi = std::max(hi, s.position.y);
    }
    EXPECT_LT(hi - lo, 0.01f) << "floating must be still";
    const Immersion imm = playerImmersion(s, p.fq());
    EXPECT_FALSE(imm.eyes) << "head above water while floating";
}

// Ches's playtest: hopping when getting into water. Jumping or falling in,
// or holding jump at the surface, must never bounce the player out of the
// water and back: vertical speed changes sign at most once after entry.
TEST(Swimming, EnteringTheWaterNeverHops) {
    Pool p;
    for (const bool holdJump : {false, true}) {
        for (const f32 dropHeight : {0.0f, 1.0f, 4.0f}) {
            MoveState s;
            s.position = {-5.5f, dropHeight, 0.5f}; // above the pool (surface at y = 0)
            MoveInput in;
            in.jump = holdJump;
            int flips = 0;
            f32 lastVy = 0.0f, lowest = 1e9f, highestAfterLowest = -1e9f;
            bool entered = false;
            for (int i = 0; i < 240; ++i) {
                s = swim(p, s, in, 1);
                if (s.position.y < 0.0f)
                    entered = true;
                if (!entered)
                    continue;
                if (s.position.y < lowest) {
                    lowest = s.position.y;
                    highestAfterLowest = s.position.y;
                }
                highestAfterLowest = std::max(highestAfterLowest, s.position.y);
                if (std::abs(s.velocity.y) > 0.05f) {
                    if (lastVy != 0.0f && (lastVy > 0.0f) != (s.velocity.y > 0.0f))
                        ++flips;
                    lastVy = s.velocity.y;
                }
            }
            EXPECT_LE(flips, 1) << "jump " << holdJump << " drop " << dropHeight;
            // Rises back only to the float depth (1.15 m, 0.85 m holding jump), never out.
            EXPECT_LT(highestAfterLowest, -0.8f) << "pops back out (jump " << holdJump << " drop " << dropHeight << ")";
            EXPECT_LT(std::abs(s.velocity.y), 0.05f) << "at rest in the end";
        }
    }
}

TEST(Swimming, CrouchDivesAndJumpSwimsUp) {
    Pool p;
    MoveState s;
    s.position = {-5.5f, -2.0f, 0.5f};
    MoveInput dive;
    dive.crouch = true;
    s = swim(p, s, dive, 60);
    EXPECT_LT(s.position.y, -6.0f);
    EXPECT_TRUE(playerImmersion(s, p.fq()).eyes);
    MoveInput up;
    up.jump = true;
    const MoveState u = swim(p, s, up, 30);
    EXPECT_GT(u.position.y, s.position.y + 2.0f);
}

TEST(Swimming, SlowerThanWalkingAndLavaIsSlowerStill) {
    MoveInput fwd;
    fwd.move = {0.0f, 1.0f};
    fwd.yaw = 1.5707964f; // look down -X, into the pool
    Pool water;
    MoveState s;
    s.position = {-10.5f, -4.0f, 0.5f};
    const MoveState w = swim(water, s, fwd, 30);
    const f32 waterDist = s.position.x - w.position.x;
    Pool lava;
    lava.fluidKind = Fluid::Lava;
    const MoveState l = swim(lava, s, fwd, 30);
    const f32 lavaDist = s.position.x - l.position.x;
    EXPECT_GT(waterDist, 1.5f);
    EXPECT_LT(waterDist, MoveTuning{}.walkSpeed);
    EXPECT_LT(lavaDist, waterDist * 0.6f);
}

TEST(Swimming, JumpingIntoALedgeClimbsOut) {
    Pool p;
    MoveState s;
    s.position = {-1.5f, -1.0f, 0.5f}; // floating next to the shore (land top at y = 1)
    MoveInput out;
    out.move = {0.0f, 1.0f};
    out.yaw = -1.5707964f; // look down +X, at the shore
    out.jump = true;
    s = swim(p, s, out, 90);
    s = swim(p, s, {}, 30); // let go and land
    EXPECT_GE(s.position.x, 0.0f);
    EXPECT_NEAR(s.position.y, 1.0f, 1e-3f);
    EXPECT_TRUE(s.onGround);
}

TEST(Swimming, WithoutFluidsMovementIsUnchanged) {
    Pool p;
    MoveState s;
    s.position = {-5.5f, -2.0f, 0.5f};
    MoveInput in;
    in.move = {0.3f, 1.0f};
    in.jump = true;
    MoveState a = s, b = s;
    for (int i = 0; i < 60; ++i) {
        a = stepMovement(a, in, p.sq(), kDt);
        b = stepMovement(b, in, p.sq(), FluidQuery{}, kDt);
    }
    EXPECT_EQ(a.position, b.position);
    EXPECT_EQ(a.velocity, b.velocity);
}

// ---- Fluid surface mesh -----------------------------------------------------------

TEST(FluidMesh, SourceTopSitsAtSevenEighthsAndInnerFacesAreCulled) {
    Blocks b;
    ChunkNeighborhood n;
    n.coord = ChunkCoord(0, 0, 0);
    // Two water sources side by side on stone.
    for (i32 z = -1; z <= kChunkSize; ++z)
        for (i32 x = -1; x <= kChunkSize; ++x)
            n.set(x, 0, z, b.core.stone);
    n.set(4, 1, 4, b.fluid.water.source);
    n.set(5, 1, 4, b.fluid.water.source);
    const meshing::MeshData m = meshing::meshChunk(n, b.reg);
    ASSERT_EQ(m.translucentVertices.size() % 4, 0u);
    // Tops (2) + sides (6: no face between the two cells, none toward the stone).
    EXPECT_EQ(m.translucentQuadCount(), 8u);
    u32 tops = 0;
    for (usize q = 0; q < m.translucentVertices.size(); q += 4) {
        const meshing::PackedVertex& v = m.translucentVertices[q];
        if (v.face() != Face::PosY)
            continue;
        ++tops;
        for (usize k = 0; k < 4; ++k)
            EXPECT_EQ(m.translucentVertices[q + k].y8(), 2u * 8u - 1u); // y = 1 + 7/8
    }
    EXPECT_EQ(tops, 2u);
}

// Water in a cave or under a roof is as dark as its surroundings (it used to
// draw at full sky light); without computed light it stays fully lit.
TEST(FluidMesh, SurfacesCarryTheVoxelLight) {
    Blocks b;
    ChunkNeighborhood n;
    n.coord = ChunkCoord(0, 0, 0);
    for (i32 z = -1; z <= kChunkSize; ++z)
        for (i32 x = -1; x <= kChunkSize; ++x)
            n.set(x, 0, z, b.core.stone);
    n.set(4, 1, 4, b.fluid.water.source);
    n.set(9, 1, 9, b.fluid.lava.source);
    {
        const meshing::MeshData m = meshing::meshChunk(n, b.reg);
        ASSERT_FALSE(m.translucentVertices.empty());
        for (const meshing::PackedVertex& v : m.translucentVertices) {
            EXPECT_EQ(v.skyLight(), 15u);
            EXPECT_EQ(v.blockLight(), 0u);
        }
    }
    n.light.assign(ChunkNeighborhood::kVolume, packLight(2, 0)); // a dim cave
    n.light[ChunkNeighborhood::index(9, 1, 9)] = packLight(2, 15); // lava lights itself
    n.light[ChunkNeighborhood::index(10, 1, 9)] = packLight(2, 14);
    n.light[ChunkNeighborhood::index(4, 2, 4)] = packLight(5, 3); // a little more above the water
    const meshing::MeshData m = meshing::meshChunk(n, b.reg);
    ASSERT_FALSE(m.translucentVertices.empty());
    for (usize q = 0; q < m.translucentVertices.size(); q += 4) {
        const meshing::PackedVertex& v = m.translucentVertices[q];
        const bool lava = v.x() >= 9;
        if (lava) {
            EXPECT_EQ(v.blockLight(), 15u);
            EXPECT_EQ(v.skyLight(), 2u);
        } else if (v.face() == Face::PosY) {
            EXPECT_EQ(v.skyLight(), 5u) << "top takes the light above it";
            EXPECT_EQ(v.blockLight(), 3u);
        } else {
            EXPECT_EQ(v.skyLight(), 2u);
            EXPECT_EQ(v.blockLight(), 0u);
        }
    }
}

TEST(FluidMesh, ChunksWithoutFluidHaveNoTranslucentQuads) {
    Blocks b;
    ChunkNeighborhood n;
    n.coord = ChunkCoord(0, 0, 0);
    for (i32 x = 0; x < kChunkSize; ++x)
        n.set(x, 3, 5, b.core.stone);
    const meshing::MeshData m = meshing::meshChunk(n, b.reg);
    EXPECT_TRUE(m.translucentVertices.empty());
    EXPECT_FALSE(m.vertices.empty());
}

TEST(FluidMesh, FlowingWaterSlopesTowardItsEdge) {
    Blocks b;
    ChunkNeighborhood n;
    n.coord = ChunkCoord(0, 0, 0);
    for (i32 z = -1; z <= kChunkSize; ++z)
        for (i32 x = -1; x <= kChunkSize; ++x)
            n.set(x, 0, z, b.core.stone);
    n.set(10, 1, 10, b.fluid.water.source);
    n.set(11, 1, 10, b.fluid.water.flowing[7]);
    n.set(12, 1, 10, b.fluid.water.flowing[6]);
    const meshing::MeshData m = meshing::meshChunk(n, b.reg);
    // The shared corner of two cells has one height: tops join without gaps.
    std::map<std::pair<u32, u32>, std::set<u32>> heights; // (x8, z8) -> y8 of top corners
    for (usize q = 0; q < m.translucentVertices.size(); q += 4)
        if (m.translucentVertices[q].face() == Face::PosY)
            for (usize k = 0; k < 4; ++k) {
                const meshing::PackedVertex& v = m.translucentVertices[q + k];
                heights[{v.x8(), v.z8()}].insert(v.y8());
            }
    for (const auto& [corner, ys] : heights)
        EXPECT_EQ(ys.size(), 1u) << "corner " << corner.first << "," << corner.second;
    // And the surface goes down toward the thin end.
    const u32 nearSource = *heights[std::make_pair(11u * 8u, 10u * 8u)].begin();
    const u32 thinEnd = *heights[std::make_pair(13u * 8u, 10u * 8u)].begin();
    EXPECT_GT(nearSource, thinEnd);
}

// Fish (creatures module) find the generated ocean: they spawn in its water
// and stay there.
TEST(FluidWorld, FishSpawnInGeneratedOceans) {
    Blocks b;
    sim::SimConfig c;
    c.viewRadiusChunks = 3;
    sim::Sim s(b.reg, c);
    s.addPlayer("Dante");
    const creatures::Catalog& cat = creatures::defaultCatalog();
    u32 fish = 0, dry = 0;
    for (int i = 0; i < 900; ++i) {
        const sim::TickResult r = s.tick({});
        if (i % 100 != 99)
            continue;
        fish = dry = 0;
        for (const net::EntityState& e : r.entities) {
            if (e.kind != net::EntityKind::Creature || cat.get(e.archetype).breathes != creatures::Medium::Water)
                continue;
            ++fish;
            if (fluidAt(s.world(), voxelAt(e.position + vec3(0.0f, 0.2f, 0.0f))) != Fluid::Water)
                ++dry;
        }
    }
    EXPECT_GT(fish, 0u);
    EXPECT_LE(dry * 10, fish) << "fish out of water"; // a few may flop on a beach for a moment
}

// Ches's playtest: holding jump against a block edge let the player hop up
// walls. The climb-out boost only lifts onto a ledge at most one block above
// the waterline; a taller wall gives no boost, in deep or shallow water.
TEST(Swimming, TallWallsAndShallowWaterGiveNoClimbBoost) {
    MoveInput in;
    in.move = {0.0f, 1.0f};
    in.yaw = -1.5707964f; // toward +X
    in.jump = true;
    {
        // Deep pool against a wall three blocks above the surface.
        auto sq = [](ivec3 v) { return v.y <= -9 || (v.x >= 0 && v.y <= 2); };
        auto fq = [](ivec3 v) { return v.x < 0 && v.y >= -8 && v.y <= -1 ? Fluid::Water : Fluid::None; };
        MoveState s;
        s.position = {-1.5f, -1.0f, 0.5f};
        f32 top = -1e9f;
        for (int i = 0; i < 150; ++i) {
            s = stepMovement(s, in, sq, fq, kDt);
            top = std::max(top, s.position.y);
        }
        EXPECT_LT(s.position.x, 0.0f) << "can't get onto a 3-high wall";
        EXPECT_LT(top, 0.0f) << "no hopping up the wall";
    }
    {
        // A block of water on flat ground, walking into a 3-high wall (two
        // above the waterline) with jump held: only ordinary jumps (apex about
        // jumpVelocity^2 / 2g = 1.14 m).
        auto sq = [](ivec3 v) { return v.y <= -1 || (v.x >= 0 && v.y <= 2); };
        auto fq = [](ivec3 v) { return v.x < 0 && v.y == 0 ? Fluid::Water : Fluid::None; };
        MoveState s;
        s.position = {-2.5f, 0.0f, 0.5f};
        f32 top = -1e9f;
        for (int i = 0; i < 150; ++i) {
            s = stepMovement(s, in, sq, fq, kDt);
            top = std::max(top, s.position.y);
        }
        EXPECT_LT(top, 1.3f);
        EXPECT_LT(s.position.x, 0.0f);
    }
}

// From the online-play thread (same playtest reports).
namespace {

// Highest the feet get while pushing into the wall at +X with jump held for 5 s,
// in three press patterns: held, mashed every other tick, released every third.
f32 peakAgainstWall(const SolidQuery& sq, const FluidQuery& fq, vec3 start) {
    f32 best = -1e9f;
    for (int pattern = 0; pattern < 3; ++pattern) {
        MoveState s;
        s.position = start;
        for (int i = 0; i < 150; ++i) {
            MoveInput in;
            in.move = {0.0f, 1.0f};
            in.yaw = -1.5707964f; // look down +X
            in.jump = pattern == 0 || (pattern == 1 && i % 2 == 0) || (pattern == 2 && i % 3 != 0);
            s = stepMovement(s, in, sq, fq, kDt);
            best = std::max(best, s.position.y);
        }
    }
    return best;
}

// Floor top at y = 0; wall columns at x = 1 of the given height; water `depth` voxels deep over x <= 0.
struct WallScene {
    i32 wallHeight = 6;
    i32 waterDepth = 0;
    SolidQuery sq() const {
        return [h = wallHeight](ivec3 v) { return v.y < 0 || (v.x >= 1 && v.y < h); };
    }
    FluidQuery fq() const {
        return [d = waterDepth](ivec3 v) {
            return v.x <= 0 && v.y >= 0 && v.y < d ? Fluid::Water : Fluid::None;
        };
    }
};

} // namespace

TEST(Swimming, HoldingJumpAgainstAWallNeverClimbsIt) {
    // Dry land: a normal jump (about 1.14 m), however jump is pressed.
    WallScene dry;
    EXPECT_LT(peakAgainstWall(dry.sq(), dry.fq(), {0.5f, 0.0f, 0.5f}), 1.2f);
    // Standing in water one block deep: still a normal jump, no climbing boost.
    WallScene shallow;
    shallow.waterDepth = 1;
    EXPECT_LT(peakAgainstWall(shallow.sq(), shallow.fq(), {0.5f, 0.0f, 0.5f}), 1.2f);
    // A two-block wall out of shallow water is a bank one block above the
    // waterline: it climbs out onto it (Ches: always get back onto land), and
    // no higher than an ordinary jump from its top.
    shallow.wallHeight = 2;
    EXPECT_LT(peakAgainstWall(shallow.sq(), shallow.fq(), {0.5f, 0.0f, 0.5f}), 3.2f);
    // Three blocks (two above the waterline) stay out of reach.
    shallow.wallHeight = 3;
    EXPECT_LT(peakAgainstWall(shallow.sq(), shallow.fq(), {0.5f, 0.0f, 0.5f}), 2.0f);
    // Deep water against a wall two blocks above the surface: no way out.
    WallScene deep;
    deep.waterDepth = 4;
    deep.wallHeight = 6;
    EXPECT_LT(peakAgainstWall(deep.sq(), deep.fq(), {0.5f, 2.9f, 0.5f}), 5.0f);
}

TEST(Swimming, ShallowWaterStepsOntoALowBlock) {
    WallScene shallow;
    shallow.waterDepth = 1;
    shallow.wallHeight = 1; // block top level with the water surface
    MoveState s;
    s.position = {0.5f, 0.0f, 0.5f};
    MoveInput in;
    in.move = {0.0f, 1.0f};
    in.yaw = -1.5707964f;
    in.jump = true;
    for (int i = 0; i < 60; ++i)
        s = stepMovement(s, in, shallow.sq(), shallow.fq(), kDt);
    EXPECT_GT(s.position.x, 1.0f);
    EXPECT_GE(s.position.y, 1.0f - 1e-3f);
}


// Ches: "If I look underwater and press W I don't go underwater." Forward
// swims along the look direction.
TEST(Swimming, ForwardFollowsTheLookPitch) {
    Pool p;
    MoveState s;
    s.position = {-5.5f, -1.15f, 0.5f}; // floating at the surface
    MoveInput in;
    in.move = {0.0f, 1.0f};
    in.yaw = 0.0f; // along -Z, open water
    in.pitch = -0.8f; // looking down
    const MoveState down = swim(p, s, in, 45);
    EXPECT_LT(down.position.y, -3.5f) << "dives";
    EXPECT_TRUE(playerImmersion(down, p.fq()).eyes);
    EXPECT_LT(down.position.z, s.position.z - 1.0f) << "and still moves forward";
    in.pitch = 0.8f; // looking up from down there: back to the surface, not out of it
    f32 top = -1e9f;
    MoveState up = down;
    for (int i = 0; i < 120; ++i) {
        up = swim(p, up, in, 1);
        top = std::max(top, up.position.y);
    }
    EXPECT_GT(up.position.y, -1.4f);
    EXPECT_LT(top, -0.5f) << "never jumps out of the water";
    in.pitch = -0.1f; // a glance just below level: stays at the surface
    const MoveState level = swim(p, s, in, 60);
    EXPECT_NEAR(level.position.y, s.position.y, 0.1f);
}

// Ches: "I can't get back onto land when I'm in more than 3 blocks of water."
// Swimming into a low ledge climbs out at any depth, with W alone or W + jump.
TEST(Swimming, ClimbsOutOfDeepWaterWithForwardAlone) {
    for (const bool jump : {false, true}) {
        Pool p; // 8 deep
        MoveState s;
        s.position = {-3.5f, -1.15f, 0.5f};
        MoveInput in;
        in.move = {0.0f, 1.0f};
        in.yaw = -1.5707964f; // toward +X, the shore (top at y = 1, a block above the water)
        in.jump = jump;
        s = swim(p, s, in, 90);
        s = swim(p, s, {}, 30);
        EXPECT_GE(s.position.x, 0.0f) << "jump " << jump;
        EXPECT_NEAR(s.position.y, 1.0f, 1e-3f) << "jump " << jump;
    }
}

// An underwater step (a block whose top is below the surface) is not a ledge:
// swimming over it gives no hop.
TEST(Swimming, UnderwaterStepsGiveNoHop) {
    auto sq = [](ivec3 v) { return v.y <= -9 || (v.x >= 0 && v.y <= -3); };
    auto fq = [](ivec3 v) { return v.y >= -8 && v.y <= -1 && !(v.x >= 0 && v.y <= -3) ? Fluid::Water : Fluid::None; };
    MoveState s;
    s.position = {-2.5f, -1.15f, 0.5f};
    MoveInput in;
    in.move = {0.0f, 1.0f};
    in.yaw = -1.5707964f;
    in.pitch = -0.6f; // swimming down into the step
    f32 top = -1e9f;
    for (int i = 0; i < 90; ++i) {
        s = stepMovement(s, in, sq, fq, kDt);
        top = std::max(top, s.position.y);
    }
    EXPECT_LT(top, -0.5f);
}
