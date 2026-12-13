// Shaped blocks: registry variants, placement orientation, collision boxes,
// step-up, ladder climbing and meshing.

#include "dc/meshing/mesher.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/shapes.hpp"
#include "dc/world/world.hpp"

#include "blocks.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <numbers>
#include <tuple>

using namespace dc;
using namespace dc::world;

namespace {

constexpr f32 kDt = 1.0f / 30.0f;
constexpr f32 kPi = std::numbers::pi_v<f32>;

struct Shapes {
    BlockRegistry reg;
    CoreBlocks core = registerCoreBlocks(reg);
    BlockId stairs = addShapedFamily(reg, [] {
        BlockDesc d = BlockDesc::uniform("stone_stairs", "stone");
        d.shape = BlockShape::Stairs;
        return d;
    }());
    BlockId slab = addShapedFamily(reg, [] {
        BlockDesc d = BlockDesc::uniform("stone_slab", "stone");
        d.shape = BlockShape::Slab;
        return d;
    }());
    BlockId ladder = addShapedFamily(reg, [] {
        BlockDesc d = BlockDesc::uniform("ladder", "ladder");
        d.shape = BlockShape::Ladder;
        return d;
    }());
    BlockId fence = addShapedFamily(reg, [] {
        BlockDesc d = BlockDesc::uniform("oak_fence", "oak_planks");
        d.shape = BlockShape::Fence;
        return d;
    }());
    BlockId grass = addShapedFamily(reg, [] {
        BlockDesc d = BlockDesc::uniform("tall_grass", "tall_grass");
        d.shape = BlockShape::Cross;
        d.solid = false;
        return d;
    }());
};

// Sparse voxel map with a stone floor at y = -1, queried like the sim does.
struct Grid {
    const BlockRegistry* reg;
    BlockId floorId;
    std::map<std::tuple<i32, i32, i32>, BlockId> blocks;
    BlockId at(ivec3 v) const {
        if (auto it = blocks.find({v.x, v.y, v.z}); it != blocks.end())
            return it->second;
        return v.y == -1 ? floorId : kAir;
    }
    CollisionQuery query() const {
        return [this](ivec3 v) {
            VoxelCollision c;
            const BlockInfo& info = reg->info(at(v));
            c.climbable = info.climbable;
            if (!info.solid)
                return c;
            u8 links = 0;
            if (info.shape == BlockShape::Fence)
                links = static_cast<u8>((fenceLinksTo(*reg, at(v + ivec3(1, 0, 0))) ? kLinkPosX : 0) |
                                        (fenceLinksTo(*reg, at(v - ivec3(1, 0, 0))) ? kLinkNegX : 0) |
                                        (fenceLinksTo(*reg, at(v + ivec3(0, 0, 1))) ? kLinkPosZ : 0) |
                                        (fenceLinksTo(*reg, at(v - ivec3(0, 0, 1))) ? kLinkNegZ : 0));
            const ShapeBoxes sb = shapeBoxes(info, links, true);
            c.count = sb.count;
            for (u32 i = 0; i < sb.count; ++i)
                c.boxes[i] = sb.boxes[i];
            return c;
        };
    }
};

MoveState run(MoveState s, const MoveInput& in, const CollisionQuery& q, int steps) {
    for (int i = 0; i < steps; ++i)
        s = stepMovement(s, in, q, kDt);
    return s;
}

} // namespace

TEST(Shapes, FamiliesRegisterOrientationVariants) {
    Shapes s;
    EXPECT_EQ(s.reg.info(s.stairs).name, "stone_stairs");
    EXPECT_EQ(*s.reg.find("stone_stairs_east"), shapedVariant(s.reg, s.stairs, Facing::East));
    EXPECT_EQ(*s.reg.find("stone_stairs_west_top"), shapedVariant(s.reg, s.stairs, Facing::West, true));
    EXPECT_EQ(*s.reg.find("stone_slab_top"), shapedVariant(s.reg, s.slab, Facing::North, true));
    EXPECT_EQ(*s.reg.find("ladder_south"), shapedVariant(s.reg, s.ladder, Facing::South));
    EXPECT_FALSE(s.reg.find("ladder_top"));
    EXPECT_FALSE(s.reg.find("oak_fence_east"));
    for (BlockId id = s.stairs; id < s.reg.size(); ++id) {
        EXPECT_FALSE(s.reg.isOpaque(id)) << s.reg.info(id).name;
        EXPECT_EQ(s.reg.info(s.reg.info(id).family).family, s.reg.info(id).family);
    }
    EXPECT_EQ(s.reg.info(*s.reg.find("stone_stairs_south_top")).family, s.stairs);
    EXPECT_TRUE(s.reg.info(s.ladder).climbable);
    EXPECT_TRUE(s.reg.info(s.ladder).cutout);
    EXPECT_EQ(s.reg.info(s.core.stone).family, s.core.stone);
    // Variants reuse the family's textures: no new layers.
    EXPECT_EQ(s.reg.texture(*s.reg.find("stone_stairs_east_top"), Face::PosY), s.reg.texture(s.core.stone, Face::PosY));
}

TEST(Shapes, PlacementFollowsViewAndClickedFace) {
    Shapes s;
    EXPECT_EQ(facingFromYaw(0.0f), Facing::North);
    EXPECT_EQ(facingFromYaw(kPi * 0.5f), Facing::West);
    EXPECT_EQ(facingFromYaw(-kPi * 0.5f), Facing::East);
    EXPECT_EQ(facingFromYaw(kPi * 0.95f), Facing::South);
    EXPECT_EQ(facingFromYaw(-kPi * 2.0f + 0.1f), Facing::North);

    const ivec3 up(0, 1, 0), down(0, -1, 0);
    // Stairs ascend in the direction the player looks; underside -> upside down.
    EXPECT_EQ(placementVariant(s.reg, s.stairs, -kPi * 0.5f, up), shapedVariant(s.reg, s.stairs, Facing::East));
    EXPECT_EQ(placementVariant(s.reg, s.stairs, 0.0f, down), shapedVariant(s.reg, s.stairs, Facing::North, true));
    // Holding any variant places from its family.
    EXPECT_EQ(placementVariant(s.reg, *s.reg.find("stone_stairs_west_top"), kPi, up),
              shapedVariant(s.reg, s.stairs, Facing::South));
    EXPECT_EQ(placementVariant(s.reg, s.slab, 1.0f, down), shapedVariant(s.reg, s.slab, Facing::North, true));
    EXPECT_EQ(placementVariant(s.reg, s.slab, 1.0f, ivec3(1, 0, 0)), s.slab);
    // Ladders face out of the clicked wall, or toward the player on floors.
    EXPECT_EQ(placementVariant(s.reg, s.ladder, 0.3f, ivec3(0, 0, -1)), shapedVariant(s.reg, s.ladder, Facing::North));
    EXPECT_EQ(placementVariant(s.reg, s.ladder, 0.3f, ivec3(1, 0, 0)), shapedVariant(s.reg, s.ladder, Facing::East));
    EXPECT_EQ(placementVariant(s.reg, s.ladder, 0.0f, up), shapedVariant(s.reg, s.ladder, Facing::South));
    EXPECT_EQ(placementVariant(s.reg, s.core.stone, 0.0f, up), s.core.stone);
}

TEST(Shapes, BoxesMatchShapes) {
    Shapes s;
    const ShapeBoxes slab = shapeBoxes(s.reg.info(s.slab));
    ASSERT_EQ(slab.count, 1u);
    EXPECT_FLOAT_EQ(slab.boxes[0].max.y, 0.5f);
    EXPECT_FLOAT_EQ(shapeBoxes(s.reg.info(*s.reg.find("stone_slab_top"))).boxes[0].min.y, 0.5f);

    // North stairs: the high step is on the -Z half.
    const ShapeBoxes north = shapeBoxes(s.reg.info(s.stairs));
    ASSERT_EQ(north.count, 2u);
    EXPECT_FLOAT_EQ(north.boxes[1].min.y, 0.5f);
    EXPECT_FLOAT_EQ(north.boxes[1].max.z, 0.5f);
    const ShapeBoxes east = shapeBoxes(s.reg.info(shapedVariant(s.reg, s.stairs, Facing::East)));
    EXPECT_FLOAT_EQ(east.boxes[1].min.x, 0.5f);
    EXPECT_FLOAT_EQ(east.boxes[1].max.z, 1.0f);
    const ShapeBoxes upside = shapeBoxes(s.reg.info(shapedVariant(s.reg, s.stairs, Facing::North, true)));
    EXPECT_FLOAT_EQ(upside.boxes[0].min.y, 0.5f);
    EXPECT_FLOAT_EQ(upside.boxes[1].max.y, 0.5f);

    // Ladder hangs on the wall behind its front.
    EXPECT_FLOAT_EQ(shapeBoxes(s.reg.info(s.ladder)).boxes[0].min.z, 0.875f);
    EXPECT_FLOAT_EQ(shapeBoxes(s.reg.info(shapedVariant(s.reg, s.ladder, Facing::West))).boxes[0].min.x, 0.875f);
    EXPECT_FLOAT_EQ(shapeBoxes(s.reg.info(shapedVariant(s.reg, s.ladder, Facing::East))).boxes[0].max.x, 0.125f);

    const BlockInfo& fence = s.reg.info(s.fence);
    EXPECT_EQ(shapeBoxes(fence).count, 1u);
    EXPECT_EQ(shapeBoxes(fence, kLinkPosX | kLinkNegZ).count, 5u);
    EXPECT_EQ(shapeBoxes(fence, kLinkPosX | kLinkNegX | kLinkPosZ | kLinkNegZ, true).count, 5u);
    EXPECT_TRUE(fenceLinksTo(s.reg, s.fence));
    EXPECT_TRUE(fenceLinksTo(s.reg, s.core.stone));
    EXPECT_FALSE(fenceLinksTo(s.reg, s.slab));
    EXPECT_EQ(shapeBoxes(s.reg.info(s.grass)).count, 0u);
}

TEST(Shapes, StandsOnSlabAndStepsUpWithoutJumping) {
    Shapes s;
    Grid g{&s.reg, s.core.stone, {}};
    g.blocks[{0, 0, -2}] = s.slab;
    g.blocks[{0, 0, -3}] = s.core.stone; // a full block behind it
    MoveState m;
    m.position = {0.5f, 0.0f, 0.5f};
    m.onGround = true;
    MoveInput fwd;
    fwd.move = {0.0f, 1.0f}; // yaw 0: forward = -Z
    m = run(m, fwd, g.query(), 15);
    EXPECT_NEAR(m.position.y, 0.5f, 1e-3f) << "stepped onto the slab";
    EXPECT_TRUE(m.onGround);
    // The full block (1 m above the floor, 0.5 m above the slab) is a 0.5 m step: climbs it too.
    m = run(m, fwd, g.query(), 7);
    EXPECT_NEAR(m.position.y, 1.0f, 1e-3f);
    EXPECT_LT(m.position.z, -2.0f);

    // A full block from the floor (1 m) is too high to step.
    Grid wall{&s.reg, s.core.stone, {}};
    wall.blocks[{0, 0, -2}] = s.core.stone;
    MoveState w;
    w.position = {0.5f, 0.0f, 0.5f};
    w.onGround = true;
    w = run(w, fwd, wall.query(), 30);
    EXPECT_NEAR(w.position.y, 0.0f, 1e-3f);
    EXPECT_NEAR(w.position.z, -0.7f, 1e-2f); // stopped against the wall
}

TEST(Shapes, WalksUpAFlightOfStairs) {
    Shapes s;
    Grid g{&s.reg, s.core.stone, {}};
    // Stairs ascending north, then a stone landing, three steps high.
    for (i32 i = 0; i < 3; ++i) {
        g.blocks[{0, i, -2 - i}] = s.stairs;
        for (i32 y = 0; y < i; ++y)
            g.blocks[{0, y, -2 - i}] = s.core.stone;
    }
    for (i32 z = -12; z <= -5; ++z)
        for (i32 y = 0; y < 3; ++y)
            g.blocks[{0, y, z}] = s.core.stone;
    MoveState m;
    m.position = {0.5f, 0.0f, 0.5f};
    m.onGround = true;
    MoveInput fwd;
    fwd.move = {0.0f, 1.0f};
    m = run(m, fwd, g.query(), 50);
    EXPECT_NEAR(m.position.y, 3.0f, 1e-3f);
    EXPECT_LT(m.position.z, -4.0f);
}

TEST(Shapes, LadderClimbsHoldsAndSlides) {
    Shapes s;
    Grid g{&s.reg, s.core.stone, {}};
    // A wall at z = -1 with a ladder facing South (it hangs on the wall at its -Z side).
    for (i32 y = 0; y < 6; ++y) {
        g.blocks[{0, y, -1}] = s.core.stone;
        g.blocks[{0, y, 0}] = shapedVariant(s.reg, s.ladder, Facing::South);
    }
    MoveState m;
    m.position = {0.5f, 0.0f, 0.6f};
    m.onGround = true;
    MoveInput fwd;
    fwd.move = {0.0f, 1.0f}; // pushing into the wall (-Z)
    m = run(m, fwd, g.query(), 30);
    EXPECT_GT(m.position.y, 2.5f) << "climbed";
    EXPECT_TRUE(m.onLadder);
    EXPECT_GE(m.position.z - 0.3f, 0.125f - 1e-3f) << "stopped at the ladder panel";

    MoveInput hold;
    hold.crouch = true;
    const f32 y = m.position.y;
    m = run(m, hold, g.query(), 15);
    EXPECT_NEAR(m.position.y, y, 1e-3f) << "crouch holds on";

    m = run(m, {}, g.query(), 60);
    EXPECT_NEAR(m.position.y, 0.0f, 1e-3f) << "slid down to the floor";
    EXPECT_LT(m.velocity.y, 1e-3f);
}

TEST(Shapes, FenceRailsBlockTheGapBetweenPosts) {
    Shapes s;
    Grid g{&s.reg, s.core.stone, {}};
    for (i32 x = -2; x <= 2; ++x)
        g.blocks[{x, 0, -2}] = s.fence;
    MoveState m;
    m.position = {0.0f, 0.0f, 0.5f}; // aimed at the seam between two posts
    m.onGround = true;
    MoveInput fwd;
    fwd.move = {0.0f, 1.0f};
    m = run(m, fwd, g.query(), 30);
    EXPECT_GT(m.position.z, -1.625f + 0.3f - 1e-2f) << "walked through the fence";
    EXPECT_NEAR(m.position.y, 0.0f, 1e-3f);
}

TEST(Shapes, WorldOverloadUsesShapes) {
    Shapes s;
    World w(s.reg);
    ChunkData c;
    for (i32 z = 0; z < kChunkSize; ++z)
        for (i32 x = 0; x < kChunkSize; ++x)
            c.set(ivec3(x, 0, z), s.core.stone);
    c.set(ivec3(4, 1, 4), s.slab);
    w.insertChunk(ChunkCoord(0, 0, 0), std::move(c));
    const VoxelCollision vc = voxelCollision(w, {4, 1, 4});
    ASSERT_EQ(vc.count, 1u);
    EXPECT_FLOAT_EQ(vc.boxes[0].max.y, 0.5f);
    MoveState m;
    m.position = {4.5f, 4.0f, 4.5f};
    for (int i = 0; i < 60; ++i)
        m = stepMovement(m, {}, w, kDt);
    EXPECT_NEAR(m.position.y, 1.5f, 1e-3f);
    EXPECT_TRUE(voxelCollision(w, {4, 1, 5}).count == 0);
}

TEST(Shapes, MeshesSlabWithPlanarUvsAndCullsHiddenBottom) {
    Shapes s;
    ChunkNeighborhood n;
    for (i32 z = -1; z <= kChunkSize; ++z)
        for (i32 x = -1; x <= kChunkSize; ++x)
            n.set(x, 0, z, s.core.stone);
    n.set(5, 1, 7, s.slab);
    const meshing::MeshData mesh = meshing::meshChunk(n, s.reg);
    // Only the stone floor (greedy) plus the slab's top and 4 sides; its bottom sits on stone.
    u32 slabQuads = 0;
    for (u32 q = 0; q < mesh.quadCount(); ++q) {
        const meshing::PackedVertex& v = mesh.vertices[q * 4];
        if (!v.planar())
            continue;
        ++slabQuads;
        EXPECT_FALSE(v.cutout());
        EXPECT_NE(v.face(), Face::NegY);
        for (u32 k = 0; k < 4; ++k) {
            const meshing::PackedVertex& c = mesh.vertices[q * 4 + k];
            EXPECT_GE(c.y8(), 8u);
            EXPECT_LE(c.y8(), 12u);
            EXPECT_GE(c.x8(), 40u);
            EXPECT_LE(c.x8(), 48u);
        }
    }
    EXPECT_EQ(slabQuads, 5u);
    // The top face is half a voxel up and sits in the +Y group.
    const u32 first = mesh.faceFirstQuad(Face::PosY);
    bool foundTop = false;
    for (u32 q = first; q < first + mesh.faceQuadCounts[2]; ++q)
        if (mesh.vertices[q * 4].planar()) {
            foundTop = true;
            EXPECT_EQ(mesh.vertices[q * 4].y8(), 12u);
        }
    EXPECT_TRUE(foundTop);
    // Floor faces under and next to the slab are still drawn (slab is not opaque).
    EXPECT_EQ(mesh.faceQuadCounts[2], 2u); // greedy floor top + slab top
}

TEST(Shapes, MeshesCrossPlantsAndLaddersAsCutout) {
    Shapes s;
    ChunkNeighborhood n;
    n.set(3, 3, 3, s.grass);
    n.set(10, 3, 3, shapedVariant(s.reg, s.ladder, Facing::East));
    const meshing::MeshData mesh = meshing::meshChunk(n, s.reg);
    // Grass: 2 double-sided diagonal quads in the +Y group. Ladder: a thin box, 6 faces.
    EXPECT_EQ(mesh.quadCount(), 4u + 6u);
    u32 cross = 0;
    for (u32 q = 0; q < mesh.quadCount(); ++q) {
        const meshing::PackedVertex& v = mesh.vertices[q * 4];
        EXPECT_TRUE(v.cutout());
        if (!v.planar()) {
            ++cross;
            EXPECT_EQ(v.face(), Face::PosY);
        }
    }
    EXPECT_EQ(cross, 4u);
    // Ladder facing East hangs on the -X side of its voxel: x from 80 to 81 eighths.
    const u32 first = mesh.faceFirstQuad(Face::PosX);
    ASSERT_EQ(mesh.faceQuadCounts[0], 1u);
    EXPECT_EQ(mesh.vertices[first * 4].x8(), 81u);
}

TEST(Shapes, ShapedQuadsTakeTheirVoxelsLight) {
    Shapes s;
    ChunkNeighborhood n;
    n.set(3, 3, 3, s.grass);
    n.set(10, 3, 3, shapedVariant(s.reg, s.ladder, Facing::East));
    n.light.assign(ChunkNeighborhood::kVolume, u8{0x00});
    n.light[ChunkNeighborhood::index(3, 3, 3)] = u8{(9 << 4) | 2};
    n.light[ChunkNeighborhood::index(10, 3, 3)] = u8{(4 << 4) | 12};
    const meshing::MeshData mesh = meshing::meshChunk(n, s.reg);
    ASSERT_EQ(mesh.quadCount(), 10u);
    for (const meshing::PackedVertex& v : mesh.vertices) {
        if (v.planar()) { // ladder
            EXPECT_EQ(v.skyLight(), 4u);
            EXPECT_EQ(v.blockLight(), 12u);
        } else { // cross plant
            EXPECT_EQ(v.skyLight(), 9u);
            EXPECT_EQ(v.blockLight(), 2u);
        }
    }
    // Without light the quads stay at full sky, bit-identical to before light.
    n.light.clear();
    for (const meshing::PackedVertex& v : meshing::meshChunk(n, s.reg).vertices) {
        EXPECT_EQ(v.skyLight(), 15u);
        EXPECT_EQ(v.blockLight(), 0u);
    }
}

TEST(Shapes, FenceMeshJoinsNeighbours) {
    Shapes s;
    ChunkNeighborhood alone, joined;
    alone.set(4, 4, 4, s.fence);
    joined.set(4, 4, 4, s.fence);
    joined.set(5, 4, 4, s.fence);
    const auto a = meshing::meshChunk(alone, s.reg);
    const auto b = meshing::meshChunk(joined, s.reg);
    EXPECT_EQ(a.quadCount(), 6u);
    // Two posts (12) plus two rails each way between them (2 x 2 x 6 = 24 faces).
    EXPECT_EQ(b.quadCount(), 12u + 24u);
}

TEST(Shapes, GameRegistersAgreedNames) {
    BlockRegistry r;
    const game::GameBlocks g = game::registerGameBlocks(r);
    for (const char* name : {"oak_stairs", "oak_slab", "pine_stairs", "pine_slab", "cobblestone_stairs",
                             "cobblestone_slab", "stone_stairs", "stone_slab", "ladder", "oak_fence", "pine_fence",
                             "tall_grass", "flower_red", "flower_gold", "oak_stairs_east_top", "ladder_west"})
        EXPECT_TRUE(r.find(name).has_value()) << name;
    EXPECT_EQ(g.shaped.ladder, *r.find("ladder"));
    EXPECT_FALSE(r.isSolid(g.shaped.tallGrass));
    // Stairs look like their material.
    const BlockId oakStairs = *r.find("oak_stairs");
    EXPECT_EQ(r.texture(oakStairs, Face::PosX), r.texture(g.surface.oakPlanks, Face::PosX));
    // New layers appended together: plants, then ladder (biome blocks register after them).
    const auto names = r.textureNames();
    const auto ladder = std::find(names.begin(), names.end(), "ladder");
    ASSERT_NE(ladder, names.end());
    ASSERT_GE(ladder - names.begin(), 3);
    EXPECT_EQ(*(ladder - 3), "tall_grass");
}

TEST(Shapes, CutoutCubesMeshTheirOuterShell) {
    BlockRegistry reg;
    registerCoreBlocks(reg);
    BlockDesc d = BlockDesc::uniform("leaves", "leaves");
    d.opaque = false;
    d.cutout = true;
    const BlockId leaves = reg.add(d);
    ChunkNeighborhood n;
    for (i32 x = 0; x < 3; ++x)
        for (i32 y = 0; y < 3; ++y)
            for (i32 z = 0; z < 3; ++z)
                n.set(4 + x, 4 + y, 4 + z, leaves);
    const meshing::MeshData mesh = meshing::meshChunk(n, reg);
    EXPECT_EQ(mesh.quadCount(), 6u * 9u); // outer faces only
    for (const meshing::PackedVertex& v : mesh.vertices)
        EXPECT_TRUE(v.cutout());
}
