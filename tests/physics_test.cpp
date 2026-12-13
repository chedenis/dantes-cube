// Shared player movement (world/physics.hpp): server and client prediction run this.

#include "dc/world/physics.hpp"
#include "dc/world/world.hpp"

#include <cmath>
#include <gtest/gtest.h>
#include <set>
#include <tuple>

using namespace dc;
using namespace dc::world;

namespace {

constexpr f32 kDt = 1.0f / 30.0f;

// Solid floor at y = -1 (top face at y = 0), plus optional extra blocks.
struct Terrain {
    std::set<std::tuple<i32, i32, i32>> blocks;
    bool floor = true;
    SolidQuery query() const {
        return [this](ivec3 v) { return (floor && v.y == -1) || blocks.contains({v.x, v.y, v.z}); };
    }
};

MoveState run(MoveState s, const MoveInput& in, const SolidQuery& q, int steps) {
    for (int i = 0; i < steps; ++i)
        s = stepMovement(s, in, q, kDt);
    return s;
}

} // namespace

TEST(Physics, FallsAndLandsOnFloor) {
    Terrain t;
    MoveState s;
    s.position = {0.5f, 5.0f, 0.5f};
    s = run(s, {}, t.query(), 60);
    EXPECT_NEAR(s.position.y, 0.0f, 1e-3f);
    EXPECT_TRUE(s.onGround);
    EXPECT_EQ(s.velocity.y, 0.0f);
    // Stays put.
    const MoveState again = run(s, {}, t.query(), 30);
    EXPECT_NEAR(again.position.y, 0.0f, 1e-3f);
    EXPECT_TRUE(again.onGround);
}

TEST(Physics, FastFallDoesNotTunnelThroughThinFloor) {
    Terrain t;
    t.floor = false;
    t.blocks.insert({0, -50, 0});
    MoveState s;
    s.position = {0.5f, 100.0f, 0.5f};
    s.velocity.y = -60.0f; // terminal velocity: 2 m per tick
    s = run(s, {}, t.query(), 200);
    EXPECT_NEAR(s.position.y, -49.0f, 1e-3f);
    EXPECT_TRUE(s.onGround);
}

TEST(Physics, WalksForwardAlongMinusZAtWalkSpeed) {
    Terrain t;
    MoveState s;
    s.position = {0.5f, 0.0f, 0.5f};
    s.onGround = true;
    MoveInput in;
    in.move = {0.0f, 1.0f};
    s = run(s, in, t.query(), 30); // one second
    EXPECT_NEAR(s.position.x, 0.5f, 1e-4f);
    EXPECT_LT(s.position.z, 0.5f - 3.5f); // yaw 0 looks down -Z; ~4.3 m/s minus acceleration
    EXPECT_NEAR(s.velocity.z, -MoveTuning{}.walkSpeed, 1e-3f);

    // Positive yaw turns toward -X.
    MoveState r;
    r.position = {0.5f, 0.0f, 0.5f};
    r.onGround = true;
    in.yaw = 1.5707964f;
    r = run(r, in, t.query(), 10);
    EXPECT_LT(r.position.x, 0.0f);
    EXPECT_NEAR(r.position.z, 0.5f, 1e-3f);
}

TEST(Physics, WallStopsMovementAndSlides) {
    Terrain t;
    for (i32 x = -20; x <= 20; ++x)
        for (i32 y = 0; y < 3; ++y)
            t.blocks.insert({x, y, -3}); // wall whose +Z face is at z = -2
    MoveState s;
    s.position = {0.5f, 0.0f, 0.5f};
    s.onGround = true;
    MoveInput in;
    in.move = {1.0f, 1.0f}; // forward-right into the wall
    s = run(s, in, t.query(), 60);
    EXPECT_NEAR(s.position.z, -2.0f + PlayerShape{}.halfWidth, 1e-3f);
    EXPECT_GT(s.position.x, 2.0f); // slid along the wall
}

TEST(Physics, JumpsAboutOneBlock) {
    Terrain t;
    MoveState s;
    s.position = {0.5f, 0.0f, 0.5f};
    s = run(s, {}, t.query(), 2);
    ASSERT_TRUE(s.onGround);
    MoveInput jump;
    jump.jump = true;
    s = stepMovement(s, jump, t.query(), kDt);
    f32 peak = s.position.y;
    for (int i = 0; i < 30; ++i) {
        s = stepMovement(s, {}, t.query(), kDt);
        peak = std::max(peak, s.position.y);
    }
    EXPECT_GT(peak, 1.0f);
    EXPECT_LT(peak, 1.5f);
    EXPECT_TRUE(s.onGround);
}

TEST(Physics, CeilingStopsJumpAndBlocksStandingUp) {
    Terrain t;
    t.blocks.insert({0, 2, 0}); // ceiling 2 m up: standing (1.8 m) fits, a jump bonks
    MoveState s;
    s.position = {0.5f, 0.0f, 0.5f};
    s.onGround = true;
    MoveInput jump;
    jump.jump = true;
    s = stepMovement(s, jump, t.query(), kDt);
    for (int i = 0; i < 30; ++i)
        s = stepMovement(s, {}, t.query(), kDt);
    EXPECT_NEAR(s.position.y, 0.0f, 1e-3f);

    // Crouched with too little head room to stand: stays crouched.
    MoveState c;
    c.position = {0.5f, 0.4f, 0.5f}; // crouched top 1.9 fits under 2.0, standing top 2.2 does not
    c.crouching = true;
    EXPECT_TRUE(stepMovement(c, {}, t.query(), kDt).crouching);
    // In the open it stands back up.
    Terrain open;
    EXPECT_FALSE(stepMovement(c, {}, open.query(), kDt).crouching);
}

TEST(Physics, DeterministicForSameInputs) {
    Terrain t;
    t.blocks.insert({2, 0, -2});
    MoveInput in;
    in.move = {0.3f, 1.0f};
    in.yaw = 0.7f;
    in.sprint = true;
    MoveState a, b;
    a.position = b.position = {0.5f, 3.0f, 0.5f};
    for (int i = 0; i < 90; ++i) {
        in.jump = (i % 20) == 0;
        a = stepMovement(a, in, t.query(), kDt);
        b = stepMovement(b, in, t.query(), kDt);
    }
    EXPECT_EQ(a.position, b.position);
    EXPECT_EQ(a.velocity, b.velocity);
}

TEST(Physics, WorldOverloadCollidesWithLoadedChunks) {
    BlockRegistry r;
    const CoreBlocks b = registerCoreBlocks(r);
    World w(r);
    ChunkData ground;
    for (i32 z = 0; z < kChunkSize; ++z)
        for (i32 x = 0; x < kChunkSize; ++x)
            ground.set(ivec3(x, kChunkSize - 1, z), b.stone); // top layer of chunk y = -1 -> voxel y = -1
    w.insertChunk(ChunkCoord(0, -1, 0), std::move(ground));
    MoveState s;
    s.position = {4.5f, 3.0f, 4.5f};
    for (int i = 0; i < 60; ++i)
        s = stepMovement(s, {}, w, kDt);
    EXPECT_NEAR(s.position.y, 0.0f, 1e-3f);
    EXPECT_TRUE(s.onGround);
}
