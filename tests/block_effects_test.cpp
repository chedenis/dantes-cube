// Block breaking effects (engine/client/src/block_effects.cpp): cracks while
// mining, chips cut from the broken block's texture, digging dust.
#include <gtest/gtest.h>

#include <set>

#include <glm/gtc/matrix_transform.hpp>

#include "block_effects.hpp"
#include "dc/world/chunk.hpp"
#include "dc/world/world.hpp"

using namespace dc;
using namespace dc::client;

namespace {

struct Fixture {
    world::BlockRegistry r;
    world::CoreBlocks b = world::registerCoreBlocks(r);
    world::World w{r};

    // Chunk (0,0,0) with a stone floor filling y < 8.
    Fixture() {
        world::ChunkData c;
        for (i32 y = 0; y < 8; ++y)
            for (i32 z = 0; z < world::kChunkSize; ++z)
                for (i32 x = 0; x < world::kChunkSize; ++x)
                    c.set(ivec3(x, y, z), b.stone);
        w.insertChunk({0, 0, 0}, std::move(c));
    }
};

bool insideBox(vec3 p, vec3 lo, vec3 hi) {
    return p.x >= lo.x && p.y >= lo.y && p.z >= lo.z && p.x <= hi.x && p.y <= hi.y && p.z <= hi.z;
}

} // namespace

TEST(BlockEffects, CracksGrowWithProgressAndStayOnTheBlock) {
    const ivec3 voxel(3, 9, -2);
    std::vector<render::WorldQuad> q;
    appendCracks(q, voxel, 0.0f, 1u);
    EXPECT_TRUE(q.empty()); // nothing before mining starts

    // Every stage spreads the cracks further and darkens them: the total
    // darkening (area x strength) grows stage by stage.
    f32 last = 0.0f;
    for (u32 stage = 0; stage < kCrackStages; ++stage) {
        q.clear();
        appendCracks(q, voxel, (static_cast<f32>(stage) + 0.5f) / static_cast<f32>(kCrackStages), 0b10u);
        f32 dark = 0.0f;
        for (const render::WorldQuad& quad : q)
            dark += glm::length(glm::cross(quad.pos[2] - quad.pos[0], quad.pos[3] - quad.pos[1])) * 0.5f *
                    static_cast<f32>(quad.color >> 24);
        EXPECT_GT(dark, last) << "stage " << stage;
        last = dark;
    }
    for (const render::WorldQuad& quad : q) {
        EXPECT_EQ(quad.viewMask, 0b10u);
        // Darkens the block's own colours, soft-edged across each line.
        EXPECT_EQ(quad.texture, render::UiTexture::Multiply);
        EXPECT_LT(quad.color & 0xFFu, 0xC0u);
        for (const vec2& uv : quad.uv)
            EXPECT_TRUE(uv.y == 0.0f || uv.y == 1.0f);
        for (const vec3& p : quad.pos)
            EXPECT_TRUE(insideBox(p, vec3(voxel) - vec3(0.01f), vec3(voxel) + vec3(1.01f)));
        // Hairlines: no quad wider than about two texels at 32 px.
        for (u32 k = 0; k < 4; ++k)
            if (quad.uv[k].y != quad.uv[(k + 1) % 4].y) { // an edge across the line
                EXPECT_LT(glm::length(quad.pos[k] - quad.pos[(k + 1) % 4]), 0.08f);
            }
        // Wound like a block face: the normal points out of the block.
        const vec3 n = glm::cross(quad.pos[1] - quad.pos[0], quad.pos[2] - quad.pos[0]);
        const vec3 mid = (quad.pos[0] + quad.pos[2]) * 0.5f;
        if (glm::length(n) > 1e-7f) {
            EXPECT_GT(glm::dot(n, mid - (vec3(voxel) + vec3(0.5f))), 0.0f);
        }
    }

    // The same voxel always cracks the same way (no flicker between frames).
    std::vector<render::WorldQuad> again;
    appendCracks(again, voxel, 0.95f, 0b10u);
    ASSERT_EQ(again.size(), q.size());
    EXPECT_EQ(again[5].pos[2], q[5].pos[2]);
    // A different voxel cracks differently.
    std::vector<render::WorldQuad> other;
    appendCracks(other, voxel + ivec3(1, 0, 0), 0.95f, 0b10u);
    EXPECT_NE(other[0].pos[0] - vec3(1, 0, 0), q[0].pos[0]);
}

TEST(BlockEffects, BreakBurstsIntoPiecesOfTheBlocksTexture) {
    Fixture f;
    BlockEffects fx;
    std::vector<BreakEvent> events;
    fx.setBreakListener([&](const BreakEvent& e) { events.push_back(e); });
    const ivec3 voxel(4, 8, 4);
    fx.blockBroken(f.r, voxel, f.b.grass, true);

    ASSERT_EQ(fx.particles().size(), BlockEffects::kChipsPerBreak);
    std::set<u32> grassLayers;
    for (u32 face = 0; face < world::kFaceCount; ++face)
        grassLayers.insert(f.r.texture(f.b.grass, static_cast<world::Face>(face)));
    for (const Particle& p : fx.particles()) {
        EXPECT_TRUE(grassLayers.contains(p.layer));
        EXPECT_TRUE(insideBox(p.position, vec3(voxel), vec3(voxel) + vec3(1.0f)));
        EXPECT_GE(p.uv0.x, 0.0f);
        EXPECT_LE(p.uv0.x + p.uvSize, 1.0f + 1e-6f);
    }
    ASSERT_EQ(events.size(), 1u); // the hook a break sound will use
    EXPECT_EQ(events[0].voxel, voxel);
    EXPECT_EQ(events[0].block, f.b.grass);
    EXPECT_TRUE(events[0].local);
}

TEST(BlockEffects, ChipsFallLandOnTheFloorAndFadeAway) {
    Fixture f;
    BlockEffects fx;
    fx.blockBroken(f.r, ivec3(4, 8, 4), f.b.stone, false); // sits on the floor at y = 8
    for (int i = 0; i < 20; ++i)
        fx.update(1.0f / 60.0f, f.w);
    ASSERT_FALSE(fx.particles().empty());
    for (int i = 0; i < 20; ++i)
        fx.update(1.0f / 60.0f, f.w);
    bool anyResting = false;
    for (const Particle& p : fx.particles()) {
        EXPECT_GE(p.position.y, 8.0f) << "fell into the floor";
        if (p.resting) {
            anyResting = true;
            EXPECT_NEAR(p.position.y, 8.0f, 0.1f);
        }
    }
    EXPECT_TRUE(anyResting);
    for (int i = 0; i < 120; ++i)
        fx.update(1.0f / 60.0f, f.w);
    EXPECT_TRUE(fx.particles().empty()); // gone within two seconds
}

TEST(BlockEffects, DiggingDustLeavesTheFaceBeingDug) {
    Fixture f;
    BlockEffects fx;
    const ivec3 voxel(4, 7, 4); // floor block, dug from above
    fx.dust(f.r, voxel, ivec3(0, 1, 0), f.b.stone, 3);
    ASSERT_EQ(fx.particles().size(), 3u);
    for (const Particle& p : fx.particles()) {
        EXPECT_GT(p.position.y, 8.0f);
        EXPECT_GT(p.velocity.y, 0.0f);
        EXPECT_LE(p.size, 0.07f); // light specks, smaller than break chips
        EXPECT_EQ(p.layer, f.r.texture(f.b.stone, world::Face::PosY));
    }
}

TEST(BlockEffects, ParticleCountIsCapped) {
    Fixture f;
    BlockEffects fx;
    for (int i = 0; i < 100; ++i)
        fx.blockBroken(f.r, ivec3(i % 16, 8, i / 16), f.b.dirt, false);
    EXPECT_EQ(fx.particles().size(), BlockEffects::kMaxParticles);
}

TEST(BlockEffects, BillboardsFaceEachViewAndSkipFarOnes) {
    Fixture f;
    BlockEffects fx;
    fx.dust(f.r, ivec3(4, 7, 4), ivec3(0, 1, 0), f.b.stone, 1);
    const vec3 eye(4.5f, 10.0f, 10.0f), target(4.5f, 8.5f, 4.5f);
    const mat4 view = glm::lookAt(eye, target, vec3(0, 1, 0));
    const EffectView views[] = {
        effectView(view, eye, 1u << 0),
        effectView(view, vec3(500.0f, 10.0f, 0.0f), 1u << 1), // far away: nothing for this view
    };
    std::vector<render::WorldQuad> q;
    fx.appendQuads(q, views);
    ASSERT_EQ(q.size(), 1u);
    EXPECT_EQ(q[0].viewMask, 1u);
    EXPECT_EQ(q[0].texture, render::UiTexture::Block);
    const vec3 n = glm::normalize(glm::cross(q[0].pos[1] - q[0].pos[0], q[0].pos[3] - q[0].pos[0]));
    const vec3 toEye = glm::normalize(eye - fx.particles()[0].position);
    EXPECT_GT(glm::dot(n, toEye), 0.95f); // faces the camera, so back-face culling keeps it
}

TEST(BlockEffects, OnlyRealBlocksLookLikeBreaks) {
    world::BlockRegistry r;
    const world::CoreBlocks b = world::registerCoreBlocks(r);
    EXPECT_FALSE(looksLikeBreak(r, world::kAir));
    EXPECT_TRUE(looksLikeBreak(r, b.stone));
    world::BlockDesc water = world::BlockDesc::uniform("water", "water");
    water.solid = false;
    water.opaque = false;
    water.fluid = world::Fluid::Water;
    water.fluidLevel = world::kFluidFull;
    water.fluidSource = true;
    const world::BlockId id = r.add(water);
    EXPECT_FALSE(looksLikeBreak(r, id)); // water draining is not a break
}

#include <filesystem>

#include "blocks.hpp"
#include "dc/client/camera.hpp"
#include "dc/meshing/mesher.hpp"
#include "render_internal.hpp"

// Cracks, chips and dust drawn by the renderer's world quad pass over the
// repo's block textures. Writes the frame to <temp>/dc_block_effects/break.png.
TEST(BlockEffects, DrawOnTheGpu) {
    world::BlockRegistry r;
    const game::GameBlocks gb = game::registerGameBlocks(r);
    const world::CoreBlocks& b = gb.core;
    render::OffscreenDesc d;
    d.width = 960;
    d.height = 540;
    auto rend = render::createOffscreenRenderer(d);
    if (!rend)
        GTEST_SKIP() << "no Vulkan 1.3 device";
    rend->loadBlockTextures(r.textureNames(), DC_BLOCK_TEXTURE_DIR);

    // A grass field with a short stone wall; one wall block is half mined.
    world::World w(r);
    world::ChunkData c;
    for (i32 z = 0; z < world::kChunkSize; ++z)
        for (i32 x = 0; x < world::kChunkSize; ++x) {
            for (i32 y = 0; y < 7; ++y)
                c.set(ivec3(x, y, z), b.dirt);
            c.set(ivec3(x, 7, z), b.grass);
        }
    for (i32 x = 12; x <= 18; ++x)
        for (i32 y = 8; y <= 9; ++y)
            c.set(ivec3(x, y, 12), b.stone);
    c.set(ivec3(13, 9, 12), world::kAir); // just broken
    w.insertChunk({0, 0, 0}, std::move(c));
    rend->upload({0, 0, 0}, meshing::meshChunk(w.gatherNeighborhood({0, 0, 0}), r));

    client::FirstPersonCamera cam;
    cam.position = vec3(15.5f, 10.0f, 16.0f);
    cam.pitch = -0.38f;
    render::View v = cam.makeView({}, static_cast<f32>(d.width) / static_cast<f32>(d.height), 128.0f);
    v.drawCrosshair = false;

    auto shoot = [&](std::span<const render::WorldQuad> quads) {
        rend->setWorldQuads(quads);
        for (int i = 0; i < 2; ++i)
            rend->render(std::span(&v, 1));
        std::vector<u8> px;
        uvec2 size;
        EXPECT_TRUE(rend->readback(px, size));
        return px;
    };
    const std::vector<u8> plain = shoot({});

    // A wall block broken a moment ago, another being dug.
    client::BlockEffects fx;
    fx.blockBroken(r, ivec3(13, 9, 12), b.stone, true);
    for (int i = 0; i < 3; ++i)
        fx.update(0.06f, w);
    for (int i = 0; i < 4; ++i) {
        fx.dust(r, ivec3(16, 9, 12), ivec3(0, 0, 1), b.stone, 2);
        fx.update(0.05f, w);
    }
    std::vector<render::WorldQuad> quads;
    client::appendCracks(quads, ivec3(16, 9, 12), 0.75f, ~0u);
    const usize crackQuads = quads.size();
    {
        // Cracks only darken the block under them (multiply), never cover it with a flat colour.
        const std::vector<u8> cracked = shoot(quads);
        u32 darker = 0, brighter = 0;
        for (usize i = 0; i < plain.size(); i += 4) {
            const int before = plain[i] + plain[i + 1] + plain[i + 2], after = cracked[i] + cracked[i + 1] + cracked[i + 2];
            darker += after < before - 6 ? 1u : 0u;
            brighter += after > before + 6 ? 1u : 0u;
        }
        EXPECT_GT(darker, 150u) << "the cracks show";
        EXPECT_EQ(brighter, 0u);
    }
    const client::EffectView ev = client::effectView(v.viewMatrix, v.position, ~0u);
    fx.appendQuads(quads, std::span(&ev, 1));
    ASSERT_GT(quads.size(), crackQuads);
    const std::vector<u8> fxPx = shoot(quads);

    u32 changed = 0;
    for (usize i = 0; i < plain.size(); i += 4)
        changed += (std::abs(plain[i] - fxPx[i]) + std::abs(plain[i + 1] - fxPx[i + 1]) +
                    std::abs(plain[i + 2] - fxPx[i + 2])) > 30
                       ? 1u
                       : 0u;
    EXPECT_GT(changed, 500u) << "cracks and chips show up";
    EXPECT_EQ(rend->validationMessageCount(), 0u);

    // Pieces of tinted layers (grass, leaves) get their tint, not the raw grey.
    render::WorldQuad grass;
    const vec3 at = v.position + vec3(0.0f, -0.4f, -1.0f);
    const client::EffectView& e = ev;
    grass.pos = {at - e.right + e.up, at - e.right - e.up, at + e.right - e.up, at + e.right + e.up};
    grass.uv = {vec2(0, 0), vec2(0, 1), vec2(1, 1), vec2(1, 0)};
    grass.texture = render::UiTexture::Block;
    grass.layer = r.texture(b.grass, world::Face::PosY);
    const std::vector<u8> green = shoot(std::span(&grass, 1));
    u32 greenish = 0, grey = 0;
    for (usize i = 0; i < green.size(); i += 4) {
        if (std::abs(green[i] - plain[i]) + std::abs(green[i + 1] - plain[i + 1]) < 20)
            continue; // not the quad
        (green[i + 1] > green[i] + 20 && green[i + 1] > green[i + 2] + 20 ? greenish : grey)++;
    }
    EXPECT_GT(greenish, grey * 4) << "grass pieces are tinted green";

    const auto dir = std::filesystem::temp_directory_path() / "dc_block_effects";
    std::filesystem::create_directories(dir);
    render::writePng(dir / "break.png", d.width, d.height, fxPx);
    render::writePng(dir / "plain.png", d.width, d.height, plain);
}
