// Townsfolk and animal figures (client): the model table matches the creature
// roster, every generated GLB loads at a sensible size, and the poses walk,
// peck, nod and fall over.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <string>

#include <glm/gtc/quaternion.hpp>

#include "dc/assets/gltf.hpp"
#include "dc/creatures/catalog.hpp"
#include "figures.hpp"

using namespace dc;
using namespace dc::client;

namespace {
vec3 up(const render::ModelInstance& i) {
    const glm::quat q(i.rotation.w, i.rotation.x, i.rotation.y, i.rotation.z);
    return q * vec3(0, 1, 0);
}
vec3 forward(const render::ModelInstance& i) {
    const glm::quat q(i.rotation.w, i.rotation.x, i.rotation.y, i.rotation.z);
    return q * vec3(0, 0, -1);
}
const FigureSpec& spec(std::string_view role) {
    for (const FigureSpec& s : townsfolkSpecs())
        if (s.role == role)
            return s;
    throw std::runtime_error("no figure " + std::string(role));
}
} // namespace

TEST(Figures, OneTownsfolkPerVillagerVariantAndAChicken) {
    const creatures::Catalog& cat = creatures::defaultCatalog();
    const auto villager = cat.find("villager");
    ASSERT_TRUE(villager);
    std::set<u8> variants;
    std::set<std::string_view> files;
    for (const FigureSpec& s : townsfolkSpecs()) {
        EXPECT_TRUE(cat.find(s.archetype)) << s.archetype;
        EXPECT_TRUE(files.insert(s.file).second) << s.file;
        if (s.archetype == "villager")
            variants.insert(s.variant);
    }
    // Every villager palette has a figure (variant = palette index).
    EXPECT_EQ(variants.size(), cat.get(*villager).model.palettes.size());
    EXPECT_EQ(variants.size(), 15u);
    EXPECT_EQ(*variants.rbegin(), 14u);
    EXPECT_TRUE(files.contains("chicken.glb"));
    EXPECT_TRUE(files.contains("deer.glb"));
    EXPECT_EQ(spec("deer").archetype, "fawn");
    EXPECT_TRUE(files.contains("rabbit.glb"));
    // Every creature that had only a box model now has Ches's Tripo figure
    // (anglerfish and ember eel wait on Tripo credits).
    for (std::string_view a : {"duck", "hedgehog", "frog", "crab", "minnow", "reef_fish", "pufferfish", "jellyfish",
                               "bat", "cave_newt", "ash_imp", "gloomling", "bone_knight"})
        EXPECT_TRUE(std::any_of(townsfolkSpecs().begin(), townsfolkSpecs().end(),
                                [&](const FigureSpec& s) { return s.archetype == a; }))
            << a;
}

TEST(Figures, GeneratedModelsLoadStandingOnTheirFeet) {
    for (const FigureSpec& s : townsfolkSpecs()) {
        assets::LoadError err;
        const auto m = assets::loadGltf(std::filesystem::path(DC_TOWNSFOLK_DIR) / s.file, &err);
        ASSERT_TRUE(m) << s.file << ": " << err.message;
        EXPECT_FALSE(m->baseColorImage.empty()) << s.file;
        EXPECT_NEAR(m->boundsMin.y, 0.0f, 1e-4f) << s.file << " feet at the origin";
        const f32 h = m->boundsMax.y;
        if (s.archetype == "chicken") {
            EXPECT_GT(h, 0.35f);
            EXPECT_LT(h, 0.6f);
        } else if (s.archetype == "fawn") {
            // About the fawn's 1.2 m collision height (antler tips 1.25 m),
            // standing centred on its feet and facing -Z (head forward).
            EXPECT_GT(h, 1.1f);
            EXPECT_LT(h, 1.4f);
            EXPECT_NEAR(m->boundsMin.x + m->boundsMax.x, 0.0f, 0.05f) << "deer is left-right symmetric";
        } else if (s.archetype == "rabbit") {
            // Bunny-sized (0.45 m to the ear tips), far smaller than the deer,
            // and its body fits the rabbit's hitbox.
            const auto& rabbit = creatures::defaultCatalog().get(*creatures::defaultCatalog().find("rabbit"));
            EXPECT_GT(h, 0.38f);
            EXPECT_LT(h, 0.52f);
            EXPECT_LE(m->boundsMax.x, rabbit.halfWidth + 0.02f);
            EXPECT_GE(m->boundsMin.x, -rabbit.halfWidth - 0.02f);
            EXPECT_LE(m->boundsMax.z, rabbit.halfWidth + 0.02f);
            EXPECT_GE(m->boundsMin.z, -rabbit.halfWidth - 0.02f);
        } else if (s.archetype == "villager") {
            EXPECT_GT(h, 1.6f) << s.file;
            EXPECT_LT(h, 2.3f) << s.file;
        } else {
            // Ches's Tripo creatures are fitted to their hitbox height (the reef
            // fish to its box model's fin tip), standing centred on their feet.
            const auto& cat = creatures::defaultCatalog();
            const f32 hitbox = cat.get(*cat.find(s.archetype)).height;
            EXPECT_GT(h, hitbox * 0.95f) << s.file;
            EXPECT_LT(h, hitbox * 1.25f) << s.file;
            EXPECT_LT(std::abs(m->boundsMin.x + m->boundsMax.x), 0.5f * (m->boundsMax.x - m->boundsMin.x))
                << s.file << " roughly centred";
        }
        EXPECT_LT(s.footHeight, h * 0.25f) << s.file;
    }
}

TEST(Figures, StandingStillFacesYawWithoutSteps) {
    FigurePose p;
    p.feet = vec3(5, 2, -1);
    p.yaw = 0.8f;
    const render::ModelInstance i = poseFigure(4, spec("guard"), p, 1.9f);
    EXPECT_EQ(i.model, 4u);
    EXPECT_EQ(i.stepHeight, 0.0f);
    EXPECT_NEAR(glm::distance(i.position, p.feet), 0.0f, 1e-5f);
    EXPECT_GT(up(i).y, 0.99f) << "the guard stands up straight";
    const vec3 f = forward(i);
    EXPECT_NEAR(std::atan2(-f.x, -f.z), 0.8f, 0.05f);
}

TEST(Figures, WalkingStepsAndWaddles) {
    FigurePose p;
    p.anim = creatures::Anim::Walk;
    p.speed = 1.3f;
    f32 minRoll = 1, maxRoll = -1;
    for (int k = 0; k < 16; ++k) {
        p.walkPhase = static_cast<f32>(k) * 0.4f;
        const render::ModelInstance i = poseFigure(1, spec("smith"), p, 1.9f);
        EXPECT_GT(i.stepHeight, 0.02f);
        minRoll = std::min(minRoll, up(i).x);
        maxRoll = std::max(maxRoll, up(i).x);
    }
    EXPECT_LT(minRoll, -0.05f);
    EXPECT_GT(maxRoll, 0.05f);
}

TEST(Figures, ChickensPeckAndTheDeadFallOver) {
    FigurePose p;
    f32 lowest = 1.0f;
    for (int k = 0; k < 64; ++k) {
        p.time = static_cast<f32>(k) * 0.05f;
        lowest = std::min(lowest, forward(poseFigure(1, spec("chicken"), p, 0.48f)).y);
    }
    EXPECT_LT(lowest, -0.4f) << "an idle chicken pecks at the ground";
    p.anim = creatures::Anim::Dead;
    const render::ModelInstance dead = poseFigure(1, spec("friar"), p, 1.8f);
    EXPECT_LT(up(dead).y, 0.2f);
    EXPECT_EQ(dead.stepHeight, 0.0f);
}

TEST(Figures, DeerGrazeGentlyInsteadOfTipping) {
    FigurePose p;
    p.anim = creatures::Anim::Graze;
    f32 lowest = 1.0f;
    for (int k = 0; k < 80; ++k) {
        p.time = static_cast<f32>(k) * 0.05f;
        lowest = std::min(lowest, forward(poseFigure(1, spec("deer"), p, 1.25f)).y);
    }
    EXPECT_LT(lowest, -0.1f) << "a grazing deer dips";
    EXPECT_GT(lowest, -0.25f) << "but a four-legged body must not tip onto its nose";
    p.anim = creatures::Anim::Idle;
    for (int k = 0; k < 120; ++k) {
        p.time = static_cast<f32>(k) * 0.05f;
        EXPECT_GT(up(poseFigure(1, spec("deer"), p, 1.25f)).y, 0.98f);
    }
}

TEST(Figures, TalkingNods) {
    FigurePose p;
    p.anim = creatures::Anim::Talk;
    f32 lowest = 1.0f;
    for (int k = 0; k < 40; ++k) {
        p.time = static_cast<f32>(k) * 0.05f;
        lowest = std::min(lowest, forward(poseFigure(1, spec("courier"), p, 1.8f)).y);
    }
    EXPECT_LT(lowest, -0.04f);
}

TEST(Figures, SkinAndHairVaryPerVillagerButNotPerFrame) {
    const FigureSpec& smith = spec("smith");
    std::set<u32> skins, hairs;
    for (u64 id = 1; id <= 200; ++id) {
        const u32 c = figureRecolor(smith, id);
        EXPECT_EQ(c, figureRecolor(smith, id)) << "stable per entity";
        EXPECT_NE(c & 0xFFFFu, 0u);
        EXPECT_NE(c >> 16, 0u);
        skins.insert(c & 0xFFFFu);
        hairs.insert(c >> 16);
    }
    EXPECT_GE(skins.size(), 8u);
    EXPECT_GE(hairs.size(), 10u);
    // Elders go grey or white: every channel high and about equal.
    for (u64 id = 1; id <= 50; ++id) {
        const u32 hair = figureRecolor(spec("mayor"), id) >> 16;
        const u32 r = (hair >> 11) * 255 / 31, g = ((hair >> 5) & 63u) * 255 / 63, b = (hair & 31u) * 255 / 31;
        EXPECT_GT(r, 120u);
        EXPECT_LT(std::max({r, g, b}) - std::min({r, g, b}), 24u);
    }
    EXPECT_EQ(figureRecolor(spec("chicken"), 7), 0u) << "animals keep their colours";
}
