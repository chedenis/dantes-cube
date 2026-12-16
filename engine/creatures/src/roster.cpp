// The game's creatures. Art direction: cute and bright on the surface (round
// proportions, big heads, big eyes, pastel colours), getting darker and
// stranger with depth (pale cave newts, a lure-lit anglerfish, ember eels in
// lava, ash imps in hell). Models are a few boxes each, in metres, feet at the
// origin, facing -Z.

#include "dc/creatures/catalog.hpp"

namespace dc::creatures {
namespace {

using worldgen::Biome;
using worldgen::Stratum;

constexpr u32 kEye = rgba(24, 20, 28);
constexpr u32 kEyeShine = rgba(250, 250, 255);
constexpr u32 kNosePink = rgba(240, 140, 160);
constexpr u32 kWhite = rgba(246, 242, 232);

struct ModelBuilder {
    Model m;
    ModelBuilder& box(vec3 min, vec3 max, u32 color, Bone bone = Bone::Body, vec3 pivot = vec3(0.0f),
                      u8 slot = 0, f32 emissive = 0.0f) {
        m.parts.push_back({min, max, pivot, color, bone, slot, emissive});
        return *this;
    }
    ModelBuilder& slot(vec3 min, vec3 max, u8 s, Bone bone = Bone::Body, vec3 pivot = vec3(0.0f)) {
        return box(min, max, 0xFFFFFFFFu, bone, pivot, s);
    }
    // Two big cute eyes on a face at z = front, centred at height y, `gap` apart.
    ModelBuilder& eyes(f32 y, f32 front, f32 gap, f32 size, Bone bone, vec3 pivot, u32 color = kEye,
                       f32 emissive = 0.0f) {
        for (f32 sx : {-1.0f, 1.0f}) {
            const vec3 c(sx * gap * 0.5f, y, front);
            box(c - vec3(size * 0.5f, size * 0.5f, 0.01f), c + vec3(size * 0.5f, size * 0.5f, 0.01f), color, bone,
                pivot, 0, emissive);
            if (emissive == 0.0f) { // a highlight makes them read as cute
                const vec3 s = c + vec3(size * 0.2f, size * 0.2f, -0.012f);
                box(s - vec3(size * 0.15f, size * 0.15f, 0.004f), s + vec3(size * 0.15f, size * 0.15f, 0.004f),
                    kEyeShine, bone, pivot);
            }
        }
        return *this;
    }
    // Four legs under a body.
    ModelBuilder& legs(f32 halfX, f32 frontZ, f32 backZ, f32 height, f32 thick, u32 color, u8 slotIdx = 0) {
        const struct { f32 x, z; Bone b; } L[4] = {{-halfX, frontZ, Bone::LegFrontLeft},
                                                   {halfX, frontZ, Bone::LegFrontRight},
                                                   {-halfX, backZ, Bone::LegBackLeft},
                                                   {halfX, backZ, Bone::LegBackRight}};
        for (const auto& l : L) {
            const vec3 pivot(l.x, height, l.z);
            box(vec3(l.x - thick, 0.0f, l.z - thick), vec3(l.x + thick, height, l.z + thick), color, l.b, pivot,
                slotIdx);
        }
        return *this;
    }
    Model build() { return std::move(m); }
};

SpawnRule rule(SpawnCategory c, std::vector<Stratum> strata, std::vector<std::string> ground, u8 gmin, u8 gmax,
               f32 weight = 1.0f) {
    SpawnRule r;
    r.category = c;
    r.strata = std::move(strata);
    r.groundBlocks = std::move(ground);
    r.groupMin = gmin;
    r.groupMax = gmax;
    r.weight = weight;
    return r;
}

// ---- Surface: grass ---------------------------------------------------------

ArchetypeDesc rabbit() {
    ArchetypeDesc a;
    a.name = "rabbit";
    a.locomotion = Locomotion::Hopper;
    a.temperament = Temperament::Skittish;
    // Bunny-sized, matching Ches's rabbit model (0.45 m to the ear tips, head
    // top 0.27 m, 0.21 x 0.28 m footprint).
    a.halfWidth = 0.14f;
    a.height = 0.3f;
    a.walkSpeed = 2.2f;
    a.runSpeed = 5.0f;
    a.jumpVelocity = 5.5f;
    a.maxHealth = 3;
    a.fearRadius = 7.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.6f}, {Behaviour::Wander, 1.0f}, {Behaviour::Graze, 0.8f},
                            {Behaviour::Flee, 1.0f}, {Behaviour::Escape, 1.0f}});
    // Everywhere with soft ground, snow included (no biome limit).
    SpawnRule r = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass", "snowy_grass", "snow", "podzol"}, 1, 3, 1.2f);
    r.needsSky = true;
    a.spawns = {r};
    const vec3 head(0.0f, 0.3f, -0.16f);
    a.model = ModelBuilder{}
                  .slot({-0.15f, 0.1f, -0.2f}, {0.15f, 0.36f, 0.2f}, 1)                       // body
                  .slot({-0.14f, 0.24f, -0.4f}, {0.14f, 0.5f, -0.16f}, 1, Bone::Head, head)    // head
                  .slot({-0.11f, 0.5f, -0.3f}, {-0.04f, 0.76f, -0.25f}, 1, Bone::Head, head)  // ears
                  .slot({0.04f, 0.5f, -0.3f}, {0.11f, 0.76f, -0.25f}, 1, Bone::Head, head)
                  .box({-0.09f, 0.52f, -0.305f}, {-0.06f, 0.72f, -0.3f}, kNosePink, Bone::Head, head)
                  .box({0.06f, 0.52f, -0.305f}, {0.09f, 0.72f, -0.3f}, kNosePink, Bone::Head, head)
                  .eyes(0.4f, -0.405f, 0.14f, 0.07f, Bone::Head, head)
                  .box({-0.03f, 0.3f, -0.415f}, {0.03f, 0.34f, -0.4f}, kNosePink, Bone::Head, head)
                  .slot({-0.07f, 0.2f, 0.2f}, {0.07f, 0.32f, 0.3f}, 2, Bone::Tail, {0.0f, 0.26f, 0.2f}) // tail puff
                  .legs(0.09f, -0.12f, 0.12f, 0.12f, 0.045f, 0, 1)
                  .build();
    a.model.palettes = {{rgba(196, 150, 110), kWhite, 0}, {rgba(250, 248, 244), rgba(255, 255, 255), 0},
                        {rgba(170, 170, 176), kWhite, 0}, {rgba(120, 96, 80), rgba(230, 220, 205), 0}};
    // Legs use slot 1 too.
    for (ModelPart& p : a.model.parts)
        if (p.bone >= Bone::LegFrontLeft && p.bone <= Bone::LegBackRight)
            p.paletteSlot = 1;
    // The box fallback was drawn for a 0.5 m hitbox; shrink it to the bunny's.
    for (ModelPart& p : a.model.parts) {
        p.min *= 0.6f;
        p.max *= 0.6f;
        p.pivot *= 0.6f;
    }
    return a;
}

ArchetypeDesc fawn() {
    ArchetypeDesc a;
    a.name = "fawn";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Skittish;
    a.halfWidth = 0.3f;
    a.height = 1.2f;
    a.bodyRadius = 0.4f; // the deer figure is about a metre long
    a.walkSpeed = 1.6f;
    a.runSpeed = 6.0f;
    a.maxHealth = 8;
    a.fearRadius = 10.0f;
    a.wanderRadius = 14.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.5f}, {Behaviour::Wander, 1.0f}, {Behaviour::Graze, 1.0f},
                            {Behaviour::Flee, 1.0f}, {Behaviour::Escape, 1.0f}});
    SpawnRule r = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass", "podzol"}, 2, 4, 0.8f);
    r.needsSky = true;
    r.biomes = {Biome::Meadow, Biome::Forest, Biome::BirchForest, Biome::DarkForest, Biome::CherryGrove, Biome::Taiga};
    a.spawns = {r};
    const vec3 head(0.0f, 0.95f, -0.38f);
    const u32 tan = rgba(201, 140, 86), spot = rgba(250, 240, 222), dark = rgba(92, 62, 44);
    a.model = ModelBuilder{}
                  .box({-0.2f, 0.55f, -0.45f}, {0.2f, 0.92f, 0.4f}, tan) // body
                  .box({-0.12f, 0.8f, -0.3f}, {-0.05f, 0.87f, -0.23f}, spot)
                  .box({0.06f, 0.82f, -0.05f}, {0.13f, 0.89f, 0.02f}, spot)
                  .box({-0.1f, 0.84f, 0.18f}, {-0.03f, 0.91f, 0.25f}, spot)
                  .box({-0.09f, 0.82f, -0.5f}, {0.09f, 1.05f, -0.34f}, tan, Bone::Head, head) // neck
                  .box({-0.15f, 0.98f, -0.7f}, {0.15f, 1.22f, -0.42f}, tan, Bone::Head, head) // head
                  .box({-0.08f, 0.98f, -0.8f}, {0.08f, 1.1f, -0.68f}, spot, Bone::Head, head) // muzzle
                  .box({-0.03f, 1.06f, -0.81f}, {0.03f, 1.1f, -0.8f}, kEye, Bone::Head, head) // nose
                  .eyes(1.12f, -0.705f, 0.17f, 0.08f, Bone::Head, head)
                  .box({-0.24f, 1.16f, -0.52f}, {-0.12f, 1.24f, -0.46f}, tan, Bone::Head, head) // ears
                  .box({0.12f, 1.16f, -0.52f}, {0.24f, 1.24f, -0.46f}, tan, Bone::Head, head)
                  .box({-0.05f, 0.78f, 0.4f}, {0.05f, 0.9f, 0.48f}, spot, Bone::Tail, {0.0f, 0.86f, 0.4f})
                  .legs(0.13f, -0.32f, 0.28f, 0.58f, 0.05f, tan)
                  .build();
    for (ModelPart& p : a.model.parts)
        if (p.bone >= Bone::LegFrontLeft && p.bone <= Bone::LegBackRight)
            p.min.y = 0.0f, p.color = p.min.y < 0.1f ? tan : tan;
    // Dark hooves.
    for (const vec3 at : {vec3(-0.13f, 0, -0.32f), vec3(0.13f, 0, -0.32f), vec3(-0.13f, 0, 0.28f), vec3(0.13f, 0, 0.28f)}) {
        const Bone b = at.z < 0 ? (at.x < 0 ? Bone::LegFrontLeft : Bone::LegFrontRight)
                                : (at.x < 0 ? Bone::LegBackLeft : Bone::LegBackRight);
        a.model.parts.push_back({at + vec3(-0.055f, 0.0f, -0.055f), at + vec3(0.055f, 0.08f, 0.055f),
                                 vec3(at.x, 0.58f, at.z), dark, b, 0, 0.0f});
    }
    return a;
}

ArchetypeDesc duck() {
    ArchetypeDesc a;
    a.name = "duck";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Skittish;
    a.canSwim = true;
    a.halfWidth = 0.2f;
    a.height = 0.55f;
    a.walkSpeed = 1.3f;
    a.runSpeed = 3.0f;
    a.maxHealth = 4;
    a.fearRadius = 4.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.7f}, {Behaviour::Wander, 1.0f}, {Behaviour::Graze, 0.5f},
                            {Behaviour::Flee, 0.8f}});
    SpawnRule grass = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass", "sand"}, 2, 4, 0.7f);
    grass.needsSky = true;
    grass.nearBlocks = {"water"};
    a.spawns = {grass};
    const vec3 head(0.0f, 0.38f, -0.14f);
    a.model = ModelBuilder{}
                  .slot({-0.15f, 0.1f, -0.2f}, {0.15f, 0.34f, 0.2f}, 1)                         // body
                  .slot({-0.13f, 0.32f, -0.3f}, {0.13f, 0.56f, -0.08f}, 2, Bone::Head, head)     // head
                  .box({-0.08f, 0.38f, -0.42f}, {0.08f, 0.44f, -0.3f}, rgba(255, 170, 40), Bone::Head, head) // bill
                  .eyes(0.48f, -0.305f, 0.13f, 0.06f, Bone::Head, head)
                  .slot({-0.19f, 0.16f, -0.12f}, {-0.15f, 0.3f, 0.14f}, 3, Bone::WingLeft, {-0.15f, 0.3f, 0.0f})
                  .slot({0.15f, 0.16f, -0.12f}, {0.19f, 0.3f, 0.14f}, 3, Bone::WingRight, {0.15f, 0.3f, 0.0f})
                  .slot({-0.08f, 0.24f, 0.2f}, {0.08f, 0.34f, 0.28f}, 1, Bone::Tail, {0.0f, 0.3f, 0.2f})
                  .box({-0.1f, 0.0f, -0.06f}, {-0.04f, 0.1f, 0.0f}, rgba(255, 160, 40), Bone::LegBackLeft, {-0.07f, 0.1f, -0.03f})
                  .box({0.04f, 0.0f, -0.06f}, {0.1f, 0.1f, 0.0f}, rgba(255, 160, 40), Bone::LegBackRight, {0.07f, 0.1f, -0.03f})
                  .build();
    a.model.palettes = {{rgba(255, 226, 90), rgba(255, 232, 110), rgba(250, 210, 70)},   // duckling
                        {rgba(250, 250, 246), rgba(255, 255, 255), rgba(236, 236, 230)},  // white
                        {rgba(150, 110, 80), rgba(40, 120, 70), rgba(110, 90, 160)}};     // mallard
    return a;
}

ArchetypeDesc hedgehog() {
    ArchetypeDesc a;
    a.name = "hedgehog";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Skittish;
    a.halfWidth = 0.18f;
    a.height = 0.3f;
    a.walkSpeed = 0.9f;
    a.runSpeed = 1.4f;
    a.maxHealth = 4;
    a.fearRadius = 3.5f;
    a.behaviours = weights({{Behaviour::Idle, 0.6f}, {Behaviour::Wander, 1.0f}, {Behaviour::Graze, 0.6f},
                            {Behaviour::Hide, 1.2f}, {Behaviour::Escape, 1.0f}});
    SpawnRule r = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass"}, 1, 1, 0.5f);
    r.needsSky = true;
    r.biomes = {Biome::Meadow, Biome::FlowerField, Biome::Forest, Biome::BirchForest, Biome::CherryGrove};
    a.spawns = {r};
    const vec3 head(0.0f, 0.12f, -0.14f);
    const u32 spine = rgba(118, 86, 64), spineTip = rgba(222, 204, 180), face = rgba(236, 206, 170);
    a.model = ModelBuilder{}
                  .box({-0.16f, 0.05f, -0.16f}, {0.16f, 0.26f, 0.2f}, spine)
                  .box({-0.12f, 0.26f, -0.12f}, {0.12f, 0.3f, 0.16f}, spineTip)
                  .box({-0.17f, 0.12f, -0.1f}, {-0.16f, 0.24f, 0.14f}, spineTip)
                  .box({0.16f, 0.12f, -0.1f}, {0.17f, 0.24f, 0.14f}, spineTip)
                  .box({-0.1f, 0.05f, -0.3f}, {0.1f, 0.19f, -0.14f}, face, Bone::Head, head)
                  .box({-0.03f, 0.1f, -0.34f}, {0.03f, 0.14f, -0.3f}, kEye, Bone::Head, head)
                  .eyes(0.15f, -0.305f, 0.1f, 0.045f, Bone::Head, head)
                  .legs(0.09f, -0.08f, 0.12f, 0.06f, 0.03f, face)
                  .build();
    return a;
}

ArchetypeDesc frog() {
    ArchetypeDesc a;
    a.name = "frog";
    a.locomotion = Locomotion::Hopper;
    a.temperament = Temperament::Docile;
    a.canSwim = true;
    a.halfWidth = 0.15f;
    a.height = 0.25f;
    a.walkSpeed = 1.8f;
    a.runSpeed = 3.0f;
    a.jumpVelocity = 5.0f;
    a.maxHealth = 2;
    a.behaviours = weights({{Behaviour::Idle, 1.0f}, {Behaviour::Wander, 0.7f}});
    // Frogs: by any water in the temperate and wet biomes, crowds of them in swamps.
    SpawnRule r = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass", "sand", "clay", "mud"}, 1, 2, 0.5f);
    r.nearBlocks = {"water"};
    r.biomes = {Biome::Meadow, Biome::FlowerField, Biome::Forest, Biome::BirchForest, Biome::DarkForest,
                Biome::Jungle, Biome::Beach};
    SpawnRule swamp = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass", "mud", "clay"}, 2, 4, 1.5f);
    swamp.biomes = {Biome::Swamp};
    a.spawns = {swamp, r};
    const vec3 head(0.0f, 0.12f, -0.1f);
    a.model = ModelBuilder{}
                  .slot({-0.14f, 0.04f, -0.16f}, {0.14f, 0.18f, 0.14f}, 1)
                  .slot({-0.13f, 0.08f, -0.24f}, {0.13f, 0.2f, -0.1f}, 1, Bone::Head, head)
                  .slot({-0.1f, 0.03f, -0.22f}, {0.1f, 0.08f, -0.1f}, 2, Bone::Head, head) // pale throat
                  .box({-0.13f, 0.17f, -0.22f}, {-0.05f, 0.25f, -0.14f}, kWhite, Bone::Head, head) // bulging eyes
                  .box({0.05f, 0.17f, -0.22f}, {0.13f, 0.25f, -0.14f}, kWhite, Bone::Head, head)
                  .box({-0.11f, 0.19f, -0.225f}, {-0.07f, 0.23f, -0.22f}, kEye, Bone::Head, head)
                  .box({0.07f, 0.19f, -0.225f}, {0.11f, 0.23f, -0.22f}, kEye, Bone::Head, head)
                  .slot({-0.2f, 0.0f, 0.0f}, {-0.1f, 0.08f, 0.16f}, 1, Bone::LegBackLeft, {-0.12f, 0.08f, 0.05f})
                  .slot({0.1f, 0.0f, 0.0f}, {0.2f, 0.08f, 0.16f}, 1, Bone::LegBackRight, {0.12f, 0.08f, 0.05f})
                  .build();
    a.model.palettes = {{rgba(110, 190, 80), rgba(220, 236, 170), 0}, {rgba(250, 140, 50), rgba(255, 220, 160), 0},
                        {rgba(80, 150, 220), rgba(200, 230, 250), 0}};
    return a;
}

// ---- Surface: beaches ---------------------------------------------------------

ArchetypeDesc crab() {
    ArchetypeDesc a;
    a.name = "crab";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Skittish;
    a.canSwim = true;
    a.halfWidth = 0.22f;
    a.height = 0.3f;
    a.walkSpeed = 1.2f;
    a.runSpeed = 2.4f;
    a.maxHealth = 4;
    a.fearRadius = 3.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.8f}, {Behaviour::Wander, 1.0f}, {Behaviour::Flee, 0.7f}});
    SpawnRule r = rule(SpawnCategory::Ground, {Stratum::Surface}, {"sand"}, 1, 3, 1.0f);
    r.needsSky = true;
    r.biomes = {Biome::Beach, Biome::Ocean};
    a.spawns = {r};
    const u32 shell = rgba(232, 90, 64), claw = rgba(246, 120, 84);
    a.model = ModelBuilder{}
                  .box({-0.2f, 0.08f, -0.15f}, {0.2f, 0.22f, 0.15f}, shell)
                  .box({-0.08f, 0.22f, -0.17f}, {-0.05f, 0.3f, -0.14f}, shell) // eye stalks
                  .box({0.05f, 0.22f, -0.17f}, {0.08f, 0.3f, -0.14f}, shell)
                  .box({-0.09f, 0.29f, -0.18f}, {-0.04f, 0.34f, -0.13f}, kEye)
                  .box({0.04f, 0.29f, -0.18f}, {0.09f, 0.34f, -0.13f}, kEye)
                  .box({-0.3f, 0.1f, -0.3f}, {-0.16f, 0.2f, -0.16f}, claw, Bone::ArmLeft, {-0.2f, 0.15f, -0.12f})
                  .box({0.16f, 0.1f, -0.3f}, {0.3f, 0.2f, -0.16f}, claw, Bone::ArmRight, {0.2f, 0.15f, -0.12f})
                  .legs(0.22f, -0.06f, 0.08f, 0.1f, 0.025f, shell)
                  .build();
    return a;
}

// ---- Water ------------------------------------------------------------------

ArchetypeDesc fishBase(const char* name) {
    ArchetypeDesc a;
    a.name = name;
    a.locomotion = Locomotion::Swimmer;
    a.breathes = Medium::Water;
    a.temperament = Temperament::Skittish;
    a.halfWidth = 0.15f;
    a.height = 0.25f;
    a.walkSpeed = 1.4f;
    a.runSpeed = 4.0f;
    a.turnRate = 5.0f;
    a.maxHealth = 2;
    a.fearRadius = 4.0f;
    a.wanderRadius = 8.0f;
    a.behaviours = weights({{Behaviour::Wander, 1.0f}, {Behaviour::Idle, 0.3f}, {Behaviour::Flee, 1.0f},
                            {Behaviour::Escape, 2.0f}});
    return a;
}

ArchetypeDesc minnow() {
    ArchetypeDesc a = fishBase("minnow");
    a.schools = true;
    a.halfWidth = 0.08f;
    a.height = 0.12f;
    a.maxHealth = 1;
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Surface, Stratum::Stone}, {}, 4, 8, 1.2f);
    r.minDepth = 2;
    a.spawns = {r};
    const vec3 tail(0.0f, 0.06f, 0.08f);
    a.model = ModelBuilder{}
                  .slot({-0.035f, 0.02f, -0.12f}, {0.035f, 0.1f, 0.08f}, 1)
                  .slot({-0.036f, 0.02f, -0.12f}, {0.036f, 0.05f, 0.08f}, 2) // pale belly
                  .slot({-0.005f, 0.02f, 0.08f}, {0.005f, 0.1f, 0.16f}, 1, Bone::Tail, tail)
                  .box({-0.037f, 0.065f, -0.1f}, {0.037f, 0.085f, -0.08f}, kEye)
                  .build();
    a.model.palettes = {{rgba(150, 176, 196), rgba(230, 236, 240), 0}, {rgba(120, 150, 110), rgba(220, 226, 200), 0}};
    return a;
}

ArchetypeDesc reefFish() {
    ArchetypeDesc a = fishBase("reef_fish");
    a.schools = true;
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Surface}, {}, 2, 4, 1.5f);
    r.minDepth = 2;
    r.nearBlocks = {"coral", "seaweed"};
    a.spawns = {r};
    a.wanderRadius = 5.0f;
    const vec3 tail(0.0f, 0.13f, 0.14f);
    a.model = ModelBuilder{}
                  .slot({-0.05f, 0.02f, -0.16f}, {0.05f, 0.24f, 0.14f}, 1)
                  .slot({-0.052f, 0.04f, -0.06f}, {0.052f, 0.22f, -0.02f}, 2) // stripe
                  .slot({-0.052f, 0.04f, 0.06f}, {0.052f, 0.22f, 0.09f}, 2)
                  .slot({-0.01f, 0.24f, -0.08f}, {0.01f, 0.3f, 0.08f}, 3) // dorsal fin
                  .slot({-0.01f, 0.05f, 0.14f}, {0.01f, 0.22f, 0.24f}, 3, Bone::Tail, tail)
                  .slot({-0.09f, 0.08f, -0.06f}, {-0.05f, 0.12f, 0.0f}, 3, Bone::FinLeft, {-0.05f, 0.1f, -0.06f})
                  .slot({0.05f, 0.08f, -0.06f}, {0.09f, 0.12f, 0.0f}, 3, Bone::FinRight, {0.05f, 0.1f, -0.06f})
                  .eyes(0.15f, -0.165f, 0.06f, 0.04f, Bone::Body, vec3(0.0f))
                  .build();
    // Eyes on the sides read better for fish: move them.
    for (ModelPart& p : a.model.parts)
        if (p.color == kEye || p.color == kEyeShine) {
            const f32 side = p.min.x < 0.0f ? -1.0f : 1.0f;
            const f32 w = p.max.x - p.min.x;
            p.min = vec3(side * 0.052f - (side < 0 ? 0.004f : 0.0f), p.min.y, -0.13f - w * 0.5f);
            p.max = vec3(p.min.x + 0.004f, p.max.y, -0.13f + w * 0.5f);
        }
    a.model.palettes = {{rgba(255, 140, 40), kWhite, rgba(30, 30, 30)},          // clown
                        {rgba(60, 110, 240), rgba(255, 220, 60), rgba(40, 60, 160)}, // tang
                        {rgba(240, 110, 190), rgba(160, 90, 230), rgba(255, 200, 230)},
                        {rgba(255, 230, 70), rgba(255, 255, 255), rgba(250, 160, 40)}};
    return a;
}

ArchetypeDesc pufferfish() {
    ArchetypeDesc a = fishBase("pufferfish");
    a.walkSpeed = 0.8f;
    a.runSpeed = 1.6f;
    a.halfWidth = 0.18f;
    a.height = 0.3f;
    a.maxHealth = 3;
    a.behaviours = weights({{Behaviour::Wander, 1.0f}, {Behaviour::Idle, 0.6f}, {Behaviour::Hide, 1.3f},
                            {Behaviour::Escape, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Surface}, {}, 1, 1, 0.5f);
    r.minDepth = 3;
    a.spawns = {r};
    const u32 body = rgba(250, 214, 96), belly = rgba(255, 246, 214), spot = rgba(170, 120, 50);
    a.model = ModelBuilder{}
                  .box({-0.14f, 0.02f, -0.16f}, {0.14f, 0.28f, 0.14f}, body)
                  .box({-0.12f, 0.01f, -0.14f}, {0.12f, 0.06f, 0.12f}, belly)
                  .box({-0.06f, 0.28f, -0.04f}, {-0.02f, 0.3f, 0.0f}, spot)
                  .box({0.04f, 0.28f, 0.04f}, {0.08f, 0.3f, 0.08f}, spot)
                  .box({-0.145f, 0.12f, 0.0f}, {-0.14f, 0.16f, 0.04f}, spot)
                  .box({-0.02f, 0.08f, 0.14f}, {0.02f, 0.22f, 0.22f}, body, Bone::Tail, {0.0f, 0.15f, 0.14f})
                  .eyes(0.18f, -0.165f, 0.14f, 0.07f, Bone::Body, vec3(0.0f))
                  .box({-0.03f, 0.08f, -0.17f}, {0.03f, 0.11f, -0.16f}, rgba(220, 120, 100))
                  .build();
    return a;
}

ArchetypeDesc jellyfish() {
    ArchetypeDesc a = fishBase("jellyfish");
    a.temperament = Temperament::Docile;
    a.walkSpeed = 0.4f;
    a.runSpeed = 0.6f;
    a.turnRate = 1.0f;
    a.halfWidth = 0.2f;
    a.height = 0.5f;
    a.behaviours = weights({{Behaviour::Wander, 1.0f}, {Behaviour::Idle, 0.8f}, {Behaviour::Escape, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Surface}, {}, 1, 3, 0.4f);
    r.minDepth = 5;
    a.spawns = {r};
    const u32 bell = rgba(255, 170, 220), tent = rgba(250, 200, 240);
    a.model = ModelBuilder{}
                  .box({-0.18f, 0.25f, -0.18f}, {0.18f, 0.45f, 0.18f}, bell, Bone::Body, vec3(0.0f), 0, 0.35f)
                  .box({-0.12f, 0.45f, -0.12f}, {0.12f, 0.5f, 0.12f}, bell, Bone::Body, vec3(0.0f), 0, 0.35f)
                  .box({-0.12f, 0.0f, -0.02f}, {-0.1f, 0.25f, 0.0f}, tent, Bone::LegFrontLeft, {-0.11f, 0.25f, 0.0f}, 0, 0.25f)
                  .box({0.1f, 0.03f, 0.0f}, {0.12f, 0.25f, 0.02f}, tent, Bone::LegFrontRight, {0.11f, 0.25f, 0.0f}, 0, 0.25f)
                  .box({-0.01f, 0.0f, -0.12f}, {0.01f, 0.25f, -0.1f}, tent, Bone::LegBackLeft, {0.0f, 0.25f, -0.11f}, 0, 0.25f)
                  .box({0.0f, 0.05f, 0.1f}, {0.02f, 0.25f, 0.12f}, tent, Bone::LegBackRight, {0.0f, 0.25f, 0.11f}, 0, 0.25f)
                  .build();
    return a;
}

ArchetypeDesc anglerfish() {
    ArchetypeDesc a = fishBase("anglerfish");
    a.temperament = Temperament::Docile;
    a.walkSpeed = 0.9f;
    a.runSpeed = 2.0f;
    a.halfWidth = 0.3f;
    a.height = 0.5f;
    a.maxHealth = 8;
    a.behaviours = weights({{Behaviour::Wander, 0.7f}, {Behaviour::Idle, 1.0f}, {Behaviour::Escape, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Water, {}, {}, 1, 1, 0.8f);
    r.maxY = -20;
    r.minDepth = 4;
    a.spawns = {r};
    const u32 skin = rgba(46, 40, 52), gum = rgba(90, 40, 50), tooth = rgba(230, 226, 210);
    const vec3 lure(0.0f, 0.5f, -0.25f);
    a.model = ModelBuilder{}
                  .box({-0.24f, 0.04f, -0.3f}, {0.24f, 0.46f, 0.25f}, skin)
                  .box({-0.22f, 0.04f, -0.36f}, {0.22f, 0.2f, -0.3f}, gum) // jaw
                  .box({-0.18f, 0.2f, -0.37f}, {-0.14f, 0.26f, -0.35f}, tooth)
                  .box({-0.04f, 0.2f, -0.37f}, {0.0f, 0.27f, -0.35f}, tooth)
                  .box({0.1f, 0.2f, -0.37f}, {0.14f, 0.25f, -0.35f}, tooth)
                  .box({-0.21f, 0.34f, -0.31f}, {-0.13f, 0.4f, -0.3f}, rgba(170, 220, 255), Bone::Body, vec3(0.0f), 0, 0.6f)
                  .box({0.13f, 0.34f, -0.31f}, {0.21f, 0.4f, -0.3f}, rgba(170, 220, 255), Bone::Body, vec3(0.0f), 0, 0.6f)
                  .box({-0.015f, 0.46f, -0.32f}, {0.015f, 0.7f, -0.28f}, skin, Bone::Lure, lure)
                  .box({-0.05f, 0.66f, -0.5f}, {0.05f, 0.76f, -0.4f}, rgba(160, 255, 220), Bone::Lure, lure, 0, 1.0f)
                  .box({-0.015f, 0.68f, -0.42f}, {0.015f, 0.72f, -0.31f}, skin, Bone::Lure, lure)
                  .box({-0.02f, 0.12f, 0.25f}, {0.02f, 0.4f, 0.4f}, skin, Bone::Tail, {0.0f, 0.25f, 0.25f})
                  .build();
    return a;
}


// ---- More fish (shipwrecks thread) -----------------------------------------------
// Fresh water gets trout and catfish, cold seas salmon, reefs angelfish and
// seahorses, the open ocean manta rays, and deep cave pools lanternfish.

// Two flat eyes, one on each side of a fish's head.
void sideEyes(ModelBuilder& b, f32 halfX, f32 y, f32 z, f32 size, u32 color = kEye, f32 emissive = 0.0f) {
    for (f32 sx : {-1.0f, 1.0f}) {
        const f32 x0 = sx < 0.0f ? -halfX - 0.004f : halfX;
        b.box({x0, y - size * 0.5f, z - size * 0.5f}, {x0 + 0.004f, y + size * 0.5f, z + size * 0.5f}, color,
              Bone::Body, vec3(0.0f), 0, emissive);
        if (emissive == 0.0f) {
            const f32 xs = sx < 0.0f ? x0 - 0.002f : x0 + 0.004f;
            b.box({xs, y + size * 0.1f, z - size * 0.3f}, {xs + 0.002f, y + size * 0.4f, z}, kEyeShine);
        }
    }
}

const std::vector<Biome> kFreshwaterBiomes = {Biome::Meadow, Biome::FlowerField, Biome::Forest, Biome::BirchForest,
                                              Biome::DarkForest, Biome::CherryGrove, Biome::Taiga, Biome::SnowyPlains,
                                              Biome::Savanna};

ArchetypeDesc trout() {
    ArchetypeDesc a = fishBase("trout");
    a.halfWidth = 0.1f;
    a.height = 0.16f;
    a.walkSpeed = 1.6f;
    a.runSpeed = 4.4f;
    a.maxHealth = 3;
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Surface}, {}, 1, 2, 1.0f);
    r.minDepth = 2;
    r.biomes = kFreshwaterBiomes;
    a.spawns = {r};
    const vec3 tail(0.0f, 0.08f, 0.14f);
    ModelBuilder b;
    b.slot({-0.05f, 0.02f, -0.2f}, {0.05f, 0.15f, 0.14f}, 1)
        .slot({-0.052f, 0.02f, -0.18f}, {0.052f, 0.06f, 0.12f}, 2)          // pale belly
        .slot({-0.053f, 0.07f, -0.14f}, {0.053f, 0.095f, 0.12f}, 3)        // the rosy stripe
        .box({-0.054f, 0.11f, -0.08f}, {0.054f, 0.125f, -0.06f}, rgba(60, 50, 40)) // speckles
        .box({-0.054f, 0.12f, 0.02f}, {0.054f, 0.135f, 0.04f}, rgba(60, 50, 40))
        .box({-0.054f, 0.1f, 0.08f}, {0.054f, 0.115f, 0.1f}, rgba(60, 50, 40))
        .slot({-0.008f, 0.15f, -0.04f}, {0.008f, 0.2f, 0.06f}, 1)          // dorsal fin
        .slot({-0.008f, 0.03f, 0.14f}, {0.008f, 0.14f, 0.24f}, 1, Bone::Tail, tail);
    sideEyes(b, 0.05f, 0.11f, -0.16f, 0.03f);
    a.model = b.build();
    a.model.palettes = {{rgba(128, 140, 92), rgba(236, 228, 200), rgba(232, 140, 140)},  // rainbow
                        {rgba(110, 104, 80), rgba(240, 214, 160), rgba(214, 150, 96)}}; // brown
    return a;
}

ArchetypeDesc salmon() {
    ArchetypeDesc a = fishBase("salmon");
    a.schools = true;
    a.halfWidth = 0.12f;
    a.height = 0.2f;
    a.walkSpeed = 1.8f;
    a.runSpeed = 4.8f;
    a.maxHealth = 3;
    SpawnRule sea = rule(SpawnCategory::Water, {Stratum::Surface}, {}, 3, 5, 0.9f);
    sea.minDepth = 3;
    sea.biomes = {Biome::Ocean, Biome::Taiga, Biome::SnowyPlains, Biome::BirchForest};
    a.spawns = {sea};
    const vec3 tail(0.0f, 0.1f, 0.18f);
    ModelBuilder b;
    b.slot({-0.06f, 0.02f, -0.24f}, {0.06f, 0.19f, 0.18f}, 1)
        .slot({-0.062f, 0.02f, -0.22f}, {0.062f, 0.07f, 0.16f}, 2) // silver-pink belly
        .slot({-0.061f, 0.15f, -0.2f}, {0.061f, 0.19f, 0.16f}, 3)  // dark back
        .slot({-0.008f, 0.19f, -0.06f}, {0.008f, 0.25f, 0.06f}, 3)
        .slot({-0.01f, 0.03f, 0.18f}, {0.01f, 0.18f, 0.3f}, 3, Bone::Tail, tail)
        .slot({-0.1f, 0.06f, -0.14f}, {-0.06f, 0.08f, -0.08f}, 1, Bone::FinLeft, {-0.06f, 0.07f, -0.14f})
        .slot({0.06f, 0.06f, -0.14f}, {0.1f, 0.08f, -0.08f}, 1, Bone::FinRight, {0.06f, 0.07f, -0.14f});
    sideEyes(b, 0.06f, 0.13f, -0.2f, 0.035f);
    a.model = b.build();
    a.model.palettes = {{rgba(236, 124, 104), rgba(250, 214, 200), rgba(96, 104, 120)},  // coral pink
                        {rgba(206, 74, 64), rgba(244, 190, 170), rgba(70, 96, 84)}};    // spawning red
    return a;
}

ArchetypeDesc angelfish() {
    ArchetypeDesc a = fishBase("angelfish");
    a.halfWidth = 0.08f;
    a.height = 0.34f;
    a.walkSpeed = 1.0f;
    a.runSpeed = 3.0f;
    a.maxHealth = 2;
    a.wanderRadius = 4.0f;
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Surface}, {}, 1, 2, 1.1f);
    r.minDepth = 2;
    r.nearBlocks = {"coral"};
    a.spawns = {r};
    const vec3 tail(0.0f, 0.17f, 0.1f);
    ModelBuilder b;
    // A tall disc: stacked slabs, widest in the middle.
    b.slot({-0.035f, 0.08f, -0.12f}, {0.035f, 0.26f, 0.1f}, 1)
        .slot({-0.035f, 0.04f, -0.08f}, {0.035f, 0.3f, 0.06f}, 1)
        .slot({-0.037f, 0.05f, -0.05f}, {0.037f, 0.29f, -0.02f}, 2) // bands
        .slot({-0.037f, 0.07f, 0.03f}, {0.037f, 0.27f, 0.06f}, 2)
        .slot({-0.006f, 0.3f, -0.04f}, {0.006f, 0.42f, 0.08f}, 3)   // sail fins up and down
        .slot({-0.006f, -0.06f, -0.02f}, {0.006f, 0.04f, 0.08f}, 3)
        .slot({-0.006f, 0.1f, 0.1f}, {0.006f, 0.24f, 0.18f}, 3, Bone::Tail, tail);
    sideEyes(b, 0.035f, 0.2f, -0.09f, 0.03f);
    a.model = b.build();
    a.model.palettes = {{rgba(250, 214, 70), rgba(40, 40, 48), rgba(250, 238, 160)},   // yellow, black bands
                        {rgba(80, 140, 240), rgba(250, 230, 90), rgba(140, 200, 255)},  // blue and gold
                        {rgba(246, 246, 240), rgba(36, 36, 40), rgba(250, 160, 60)},    // zebra
                        {rgba(250, 150, 70), rgba(250, 250, 250), rgba(250, 100, 60)}}; // tangerine
    return a;
}

ArchetypeDesc seahorse() {
    ArchetypeDesc a = fishBase("seahorse");
    a.temperament = Temperament::Docile;
    a.halfWidth = 0.06f;
    a.height = 0.26f;
    a.walkSpeed = 0.35f;
    a.runSpeed = 0.7f;
    a.turnRate = 2.0f;
    a.maxHealth = 1;
    a.wanderRadius = 3.0f;
    a.behaviours = weights({{Behaviour::Idle, 1.2f}, {Behaviour::Wander, 0.6f}, {Behaviour::Escape, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Surface}, {}, 1, 2, 0.7f);
    r.minDepth = 2;
    r.nearBlocks = {"seaweed", "coral"};
    a.spawns = {r};
    const vec3 head(0.0f, 0.2f, 0.0f);
    ModelBuilder b;
    // Upright: a curled tail, a round belly, the head bent forward with a snout.
    b.slot({-0.02f, 0.0f, 0.0f}, {0.02f, 0.06f, 0.04f}, 1, Bone::Tail, {0.0f, 0.08f, 0.0f})  // curl
        .slot({-0.02f, 0.04f, -0.02f}, {0.02f, 0.09f, 0.02f}, 1, Bone::Tail, {0.0f, 0.08f, 0.0f})
        .slot({-0.04f, 0.08f, -0.04f}, {0.04f, 0.19f, 0.04f}, 1)                               // belly
        .slot({-0.041f, 0.09f, -0.045f}, {0.041f, 0.17f, -0.03f}, 2)                          // pale chest
        .slot({-0.035f, 0.18f, -0.03f}, {0.035f, 0.25f, 0.04f}, 1, Bone::Head, head)          // head
        .slot({-0.015f, 0.19f, -0.1f}, {0.015f, 0.22f, -0.03f}, 1, Bone::Head, head)          // snout
        .slot({-0.01f, 0.25f, -0.01f}, {0.01f, 0.27f, 0.03f}, 3, Bone::Head, head)            // crown
        .slot({-0.004f, 0.11f, 0.04f}, {0.004f, 0.17f, 0.07f}, 3, Bone::FinRight, {0.0f, 0.14f, 0.04f}); // back fin
    sideEyes(b, 0.035f, 0.225f, -0.005f, 0.022f);
    // The eyes ride on the head.
    for (ModelPart& part : b.m.parts)
        if (part.color == kEye || part.color == kEyeShine) {
            part.bone = Bone::Head;
            part.pivot = head;
        }
    a.model = b.build();
    a.model.palettes = {{rgba(250, 196, 70), rgba(255, 236, 170), rgba(240, 130, 60)},   // sunny
                        {rgba(246, 140, 170), rgba(255, 214, 226), rgba(200, 100, 160)}, // pink
                        {rgba(120, 190, 140), rgba(214, 240, 200), rgba(80, 140, 110)}}; // weed green
    return a;
}

ArchetypeDesc mantaRay() {
    ArchetypeDesc a = fishBase("manta_ray");
    a.temperament = Temperament::Docile;
    a.halfWidth = 0.45f;
    a.height = 0.25f;
    a.walkSpeed = 1.1f;
    a.runSpeed = 2.4f;
    a.turnRate = 1.5f;
    a.maxHealth = 10;
    a.wanderRadius = 14.0f;
    a.behaviours = weights({{Behaviour::Wander, 1.4f}, {Behaviour::Idle, 0.3f}, {Behaviour::Escape, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Surface}, {}, 1, 1, 0.35f);
    r.minDepth = 6;
    r.biomes = {Biome::Ocean};
    a.spawns = {r};
    const u32 back = rgba(58, 70, 96), belly = rgba(236, 236, 240), tip = rgba(40, 50, 72);
    ModelBuilder b;
    b.box({-0.2f, 0.04f, -0.36f}, {0.2f, 0.18f, 0.24f}, back)
        .box({-0.19f, 0.03f, -0.34f}, {0.19f, 0.05f, 0.22f}, belly)
        .box({-0.06f, 0.18f, -0.2f}, {0.06f, 0.2f, 0.0f}, rgba(80, 94, 122))           // a lighter ridge
        .box({-0.2f, 0.06f, -0.46f}, {-0.12f, 0.12f, -0.36f}, back, Bone::Head, {0.0f, 0.1f, -0.36f}) // head lobes
        .box({0.12f, 0.06f, -0.46f}, {0.2f, 0.12f, -0.36f}, back, Bone::Head, {0.0f, 0.1f, -0.36f})
        // Wide wings that sweep as it glides.
        .box({-0.75f, 0.08f, -0.24f}, {-0.2f, 0.13f, 0.14f}, back, Bone::FinLeft, {-0.2f, 0.1f, -0.05f})
        .box({-0.95f, 0.09f, -0.12f}, {-0.75f, 0.12f, 0.08f}, tip, Bone::FinLeft, {-0.2f, 0.1f, -0.05f})
        .box({0.2f, 0.08f, -0.24f}, {0.75f, 0.13f, 0.14f}, back, Bone::FinRight, {0.2f, 0.1f, -0.05f})
        .box({0.75f, 0.09f, -0.12f}, {0.95f, 0.12f, 0.08f}, tip, Bone::FinRight, {0.2f, 0.1f, -0.05f})
        .box({-0.015f, 0.08f, 0.24f}, {0.015f, 0.11f, 0.8f}, tip, Bone::Tail, {0.0f, 0.1f, 0.24f});
    sideEyes(b, 0.2f, 0.12f, -0.3f, 0.04f);
    a.model = b.build();
    return a;
}

ArchetypeDesc lanternfish() {
    ArchetypeDesc a = fishBase("lanternfish");
    a.schools = true;
    a.temperament = Temperament::Skittish;
    a.halfWidth = 0.07f;
    a.height = 0.12f;
    a.maxHealth = 1;
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Stone, Stratum::Deep}, {}, 3, 6, 1.0f);
    r.maxY = -20;
    r.minDepth = 2;
    a.spawns = {r};
    const u32 body = rgba(40, 46, 70), glow = rgba(140, 240, 255), fin = rgba(30, 34, 52);
    const vec3 tail(0.0f, 0.06f, 0.08f);
    ModelBuilder b;
    b.box({-0.035f, 0.02f, -0.13f}, {0.035f, 0.11f, 0.08f}, body)
        // A row of glowing photophores along each flank and one on the brow.
        .box({-0.037f, 0.03f, -0.1f}, {0.037f, 0.045f, -0.08f}, glow, Bone::Body, vec3(0.0f), 0, 1.0f)
        .box({-0.037f, 0.03f, -0.05f}, {0.037f, 0.045f, -0.03f}, glow, Bone::Body, vec3(0.0f), 0, 1.0f)
        .box({-0.037f, 0.03f, 0.0f}, {0.037f, 0.045f, 0.02f}, glow, Bone::Body, vec3(0.0f), 0, 1.0f)
        .box({-0.037f, 0.03f, 0.05f}, {0.037f, 0.045f, 0.07f}, glow, Bone::Body, vec3(0.0f), 0, 1.0f)
        .box({-0.012f, 0.11f, -0.13f}, {0.012f, 0.125f, -0.1f}, glow, Bone::Body, vec3(0.0f), 0, 1.0f)
        .box({-0.005f, 0.02f, 0.08f}, {0.005f, 0.1f, 0.16f}, fin, Bone::Tail, tail);
    sideEyes(b, 0.035f, 0.08f, -0.1f, 0.035f, rgba(200, 240, 255), 0.5f);
    a.model = b.build();
    return a;
}

ArchetypeDesc catfish() {
    ArchetypeDesc a = fishBase("catfish");
    a.temperament = Temperament::Docile;
    a.halfWidth = 0.14f;
    a.height = 0.18f;
    a.walkSpeed = 0.8f;
    a.runSpeed = 2.6f;
    a.maxHealth = 5;
    a.behaviours = weights({{Behaviour::Idle, 1.0f}, {Behaviour::Wander, 0.7f}, {Behaviour::Escape, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Water, {Stratum::Surface}, {}, 1, 1, 0.8f);
    r.minDepth = 2;
    r.biomes = {Biome::Swamp, Biome::Jungle, Biome::DarkForest, Biome::Savanna};
    a.spawns = {r};
    const u32 skin = rgba(110, 104, 84), belly = rgba(214, 206, 176), whisker = rgba(70, 62, 50);
    const vec3 tail(0.0f, 0.08f, 0.2f);
    ModelBuilder b;
    b.box({-0.11f, 0.02f, -0.3f}, {0.11f, 0.14f, 0.2f}, skin) // a broad flat head and body
        .box({-0.1f, 0.01f, -0.28f}, {0.1f, 0.04f, 0.18f}, belly)
        .box({-0.06f, 0.14f, -0.06f}, {0.06f, 0.17f, 0.04f}, skin) // a low back fin
        .box({-0.2f, 0.05f, -0.31f}, {-0.11f, 0.065f, -0.29f}, whisker) // whiskers
        .box({0.11f, 0.05f, -0.31f}, {0.2f, 0.065f, -0.29f}, whisker)
        .box({-0.16f, 0.025f, -0.3f}, {-0.1f, 0.04f, -0.28f}, whisker)
        .box({0.1f, 0.025f, -0.3f}, {0.16f, 0.04f, -0.28f}, whisker)
        .box({-0.04f, 0.04f, 0.2f}, {0.04f, 0.12f, 0.4f}, skin, Bone::Tail, tail)
        .box({-0.005f, 0.02f, 0.36f}, {0.005f, 0.14f, 0.46f}, skin, Bone::Tail, tail);
    sideEyes(b, 0.11f, 0.1f, -0.24f, 0.025f);
    a.model = b.build();
    return a;
}

// ---- Caves and deep -----------------------------------------------------------

ArchetypeDesc bat() {
    ArchetypeDesc a;
    a.name = "bat";
    a.locomotion = Locomotion::Flier;
    a.temperament = Temperament::Skittish;
    a.schools = true;
    a.halfWidth = 0.15f;
    a.height = 0.3f;
    a.walkSpeed = 3.0f;
    a.runSpeed = 5.0f;
    a.turnRate = 7.0f;
    a.maxHealth = 3;
    a.fearRadius = 5.0f;
    a.behaviours = weights({{Behaviour::Wander, 1.0f}, {Behaviour::Roost, 0.6f}, {Behaviour::Flee, 0.8f}});
    SpawnRule r = rule(SpawnCategory::Cave, {Stratum::Stone, Stratum::Deep}, {}, 2, 4, 1.0f);
    r.needsCover = true;
    a.spawns = {r};
    const u32 fur = rgba(70, 58, 66), wing = rgba(48, 40, 50), ear = rgba(110, 80, 90);
    const vec3 head(0.0f, 0.18f, -0.06f);
    a.model = ModelBuilder{}
                  .box({-0.07f, 0.06f, -0.08f}, {0.07f, 0.22f, 0.1f}, fur)
                  .box({-0.08f, 0.14f, -0.2f}, {0.08f, 0.28f, -0.06f}, fur, Bone::Head, head)
                  .box({-0.08f, 0.28f, -0.14f}, {-0.03f, 0.36f, -0.1f}, ear, Bone::Head, head)
                  .box({0.03f, 0.28f, -0.14f}, {0.08f, 0.36f, -0.1f}, ear, Bone::Head, head)
                  .eyes(0.22f, -0.205f, 0.08f, 0.035f, Bone::Head, head, rgba(255, 210, 120), 0.6f)
                  .box({-0.42f, 0.17f, -0.06f}, {-0.07f, 0.19f, 0.12f}, wing, Bone::WingLeft, {-0.07f, 0.18f, 0.0f})
                  .box({0.07f, 0.17f, -0.06f}, {0.42f, 0.19f, 0.12f}, wing, Bone::WingRight, {0.07f, 0.18f, 0.0f})
                  .build();
    return a;
}

ArchetypeDesc caveNewt() {
    ArchetypeDesc a;
    a.name = "cave_newt";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Skittish;
    a.canSwim = true;
    a.halfWidth = 0.15f;
    a.height = 0.2f;
    a.walkSpeed = 0.8f;
    a.runSpeed = 2.0f;
    a.maxHealth = 4;
    a.fearRadius = 3.0f;
    a.behaviours = weights({{Behaviour::Idle, 1.0f}, {Behaviour::Wander, 0.8f}, {Behaviour::Flee, 0.6f}});
    SpawnRule r = rule(SpawnCategory::Cave, {Stratum::Stone, Stratum::Deep}, {}, 1, 2, 0.8f);
    r.needsCover = true;
    r.maxY = -24;
    a.spawns = {r};
    const u32 pale = rgba(214, 198, 206), mottle = rgba(120, 100, 120), gill = rgba(200, 90, 110);
    const vec3 head(0.0f, 0.08f, -0.2f);
    a.model = ModelBuilder{}
                  .box({-0.07f, 0.03f, -0.22f}, {0.07f, 0.12f, 0.12f}, pale)
                  .box({-0.04f, 0.12f, -0.12f}, {0.0f, 0.125f, -0.06f}, mottle)
                  .box({0.01f, 0.12f, 0.0f}, {0.05f, 0.125f, 0.06f}, mottle)
                  .box({-0.08f, 0.03f, -0.36f}, {0.08f, 0.11f, -0.2f}, pale, Bone::Head, head)
                  .box({-0.12f, 0.06f, -0.26f}, {-0.08f, 0.14f, -0.24f}, gill, Bone::Head, head)
                  .box({0.08f, 0.06f, -0.26f}, {0.12f, 0.14f, -0.24f}, gill, Bone::Head, head)
                  .eyes(0.09f, -0.365f, 0.1f, 0.025f, Bone::Head, head, rgba(255, 90, 90), 0.5f)
                  .box({-0.03f, 0.04f, 0.12f}, {0.03f, 0.09f, 0.34f}, pale, Bone::Tail, {0.0f, 0.06f, 0.12f})
                  .legs(0.09f, -0.16f, 0.06f, 0.04f, 0.02f, pale)
                  .build();
    return a;
}

ArchetypeDesc emberEel() {
    ArchetypeDesc a = fishBase("ember_eel");
    a.breathes = Medium::Lava;
    a.fireproof = true;
    a.temperament = Temperament::Docile;
    a.halfWidth = 0.12f;
    a.height = 0.2f;
    a.walkSpeed = 1.2f;
    a.maxHealth = 6;
    a.behaviours = weights({{Behaviour::Wander, 1.0f}, {Behaviour::Idle, 0.4f}, {Behaviour::Escape, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Lava, {Stratum::Stone, Stratum::Deep, Stratum::Hell}, {}, 1, 2, 1.0f);
    r.minDepth = 2;
    a.spawns = {r};
    const u32 crust = rgba(60, 30, 26), glow = rgba(255, 140, 40), hot = rgba(255, 220, 120);
    const vec3 tail(0.0f, 0.1f, 0.2f);
    a.model = ModelBuilder{}
                  .box({-0.06f, 0.04f, -0.3f}, {0.06f, 0.16f, 0.2f}, crust)
                  .box({-0.065f, 0.06f, -0.2f}, {0.065f, 0.08f, 0.18f}, glow, Bone::Body, vec3(0.0f), 0, 1.0f)
                  .box({-0.05f, 0.05f, 0.2f}, {0.05f, 0.14f, 0.5f}, crust, Bone::Tail, tail)
                  .box({-0.055f, 0.07f, 0.22f}, {0.055f, 0.09f, 0.48f}, glow, Bone::Tail, tail, 0, 1.0f)
                  .eyes(0.13f, -0.305f, 0.07f, 0.03f, Bone::Body, vec3(0.0f), hot, 1.0f)
                  .build();
    return a;
}

// ---- People -------------------------------------------------------------------

Model humanoid(u8 skinSlot, u8 shirtSlot, u8 pantsSlot, f32 scale) {
    const vec3 head(0.0f, 1.2f, 0.0f);
    Model m = ModelBuilder{}
                  .slot({-0.22f, 0.62f, -0.13f}, {0.22f, 1.2f, 0.13f}, shirtSlot)          // torso
                  .slot({-0.26f, 1.2f, -0.26f}, {0.26f, 1.72f, 0.26f}, skinSlot, Bone::Head, head) // big head
                  .eyes(1.42f, -0.265f, 0.2f, 0.09f, Bone::Head, head)
                  .box({-0.08f, 1.3f, -0.265f}, {0.08f, 1.33f, -0.26f}, rgba(200, 110, 110), Bone::Head, head) // smile
                  .slot({-0.36f, 0.66f, -0.08f}, {-0.22f, 1.18f, 0.08f}, shirtSlot, Bone::ArmLeft, {-0.29f, 1.14f, 0.0f})
                  .slot({0.22f, 0.66f, -0.08f}, {0.36f, 1.18f, 0.08f}, shirtSlot, Bone::ArmRight, {0.29f, 1.14f, 0.0f})
                  .slot({-0.2f, 0.0f, -0.1f}, {-0.02f, 0.62f, 0.1f}, pantsSlot, Bone::LegFrontLeft, {-0.11f, 0.62f, 0.0f})
                  .slot({0.02f, 0.0f, -0.1f}, {0.2f, 0.62f, 0.1f}, pantsSlot, Bone::LegFrontRight, {0.11f, 0.62f, 0.0f})
                  .build();
    m.scale = scale;
    return m;
}

ArchetypeDesc villager() {
    ArchetypeDesc a;
    a.name = "villager";
    a.kind = net::EntityKind::Npc;
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Villager;
    a.halfWidth = 0.3f; // fits 1 m doors
    a.height = 1.7f;
    a.bodyRadius = 0.45f; // the townsfolk figures are ~1.2 m across (arms) and 0.9 m deep
    a.walkSpeed = 1.3f;
    a.runSpeed = 3.0f;
    a.maxHealth = 20;
    a.thinkHz = 2.0f;
    a.wanderRadius = 12.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.6f}, {Behaviour::Wander, 0.5f}, {Behaviour::Visit, 1.0f},
                            {Behaviour::Socialize, 0.8f}, {Behaviour::GoHome, 1.0f}, {Behaviour::Escape, 1.0f},
                            {Behaviour::Sleep, 1.0f}, {Behaviour::Work, 1.0f}});
    SpawnRule r;
    r.category = SpawnCategory::Settlement;
    a.spawns = {r};
    a.model = humanoid(1, 2, 3, 1.0f);
    // Hair on top of the head.
    a.model.parts.push_back({{-0.27f, 1.62f, -0.27f}, {0.27f, 1.76f, 0.27f}, {0.0f, 1.2f, 0.0f}, 0, Bone::Head, 0, 0.0f});
    a.model.parts.back().color = rgba(110, 70, 40);
    // One palette per townsperson (skin, clothes, trousers), in the order of
    // the client's townsfolk models (engine/client/src/townsfolk.cpp), so the
    // box fallback wears the same colours as the voxel model.
    a.model.palettes = {{rgba(0xe7, 0xb9, 0x8f), rgba(0x6b, 0x44, 0x28), rgba(0x4a, 0x2f, 0x1d)},  // friar
                        {rgba(0xf1, 0xc8, 0xa6), rgba(0xa8, 0x32, 0x2c), rgba(0x7c, 0x26, 0x22)},  // flower seller
                        {rgba(0xea, 0xc3, 0xa0), rgba(0xc2, 0xb4, 0x8e), rgba(0x6f, 0x66, 0x50)},  // courier
                        {rgba(0xef, 0xc4, 0xa0), rgba(0x7f, 0x8f, 0x7a), rgba(0x5a, 0x4a, 0x38)},  // guard
                        {rgba(0xdc, 0xb0, 0x8a), rgba(0x7a, 0x52, 0x32), rgba(0x3a, 0x30, 0x30)},  // lamplighter
                        {rgba(0xf0, 0xc6, 0xa4), rgba(0x4e, 0x7a, 0x3c), rgba(0x3c, 0x3a, 0x2c)},  // gardener
                        {rgba(0xf0, 0xc4, 0xa2), rgba(0x7b, 0x52, 0x34), rgba(0x5c, 0x3d, 0x27)},  // weaver
                        {rgba(0xe9, 0xbb, 0x96), rgba(0x8a, 0x2a, 0x26), rgba(0x4a, 0x2a, 0x22)},  // miner
                        {rgba(0xe4, 0xb4, 0x8e), rgba(0x6a, 0x68, 0x66), rgba(0x4a, 0x48, 0x46)},  // smith
                        {rgba(0xe9, 0xbd, 0x98), rgba(0xc9, 0xa7, 0x7c), rgba(0x8f, 0x74, 0x54)},  // trapper
                        {rgba(0xdf, 0xa9, 0x82), rgba(0xb5, 0x9b, 0x6c), rgba(0x9c, 0x84, 0x58)},  // tinker
                        {rgba(0xf3, 0xd3, 0xbd), rgba(0x5f, 0x9a, 0x7c), rgba(0x3d, 0x5c, 0x4a)},  // herbalist
                        {rgba(0x6e, 0x44, 0x29), rgba(0xa8, 0x7b, 0x52), rgba(0x3b, 0x26, 0x19)},  // hunter
                        {rgba(0xf2, 0xcd, 0xb2), rgba(0xec, 0xe6, 0xda), rgba(0x2c, 0x2f, 0x3d)},  // apothecary
                        {rgba(0xea, 0xb9, 0x96), rgba(0x6e, 0x73, 0x78), rgba(0x3a, 0x3b, 0x40)}}; // mayor
    // Append only: variant i is townsfolk i (game/assets/models/townsfolk).
    return a;
}

// ---- Town guardian (workstream K) -------------------------------------------

// Moss guardian: a big, gentle mossy stone keeper, one per town. It strolls the
// plaza with a flower on its head and pounds any monster that comes into town.
// Players and villagers are never its business (players cannot hit it either).
ArchetypeDesc mossGuardian() {
    ArchetypeDesc a;
    a.name = "moss_guardian";
    a.kind = net::EntityKind::Npc;
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Guardian;
    a.halfWidth = 0.45f;
    a.height = 2.3f;
    a.bodyRadius = 0.7f;
    a.walkSpeed = 1.0f;
    a.runSpeed = 2.8f;
    a.jumpVelocity = 8.6f;
    a.turnRate = 4.0f;
    a.maxHealth = 100;
    a.thinkHz = 3.0f;
    a.wanderRadius = 10.0f;
    a.senseRadius = 20.0f;
    a.attackReach = 2.2f;
    a.attackDamage = 12;
    a.attackCooldown = 1.4f;
    a.attackKnockback = 7.0f;
    a.knockbackResistance = 1.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.8f}, {Behaviour::Wander, 0.6f}, {Behaviour::Visit, 0.5f},
                            {Behaviour::GoHome, 1.0f}, {Behaviour::Hunt, 1.5f}, {Behaviour::Attack, 2.0f},
                            {Behaviour::Escape, 1.0f}});
    SpawnRule r;
    r.category = SpawnCategory::Settlement;
    a.spawns = {r};
    const vec3 head(0.0f, 1.9f, -0.05f);
    const u32 moss = rgba(110, 160, 80), petal = rgba(250, 210, 90), eye = rgba(255, 220, 140);
    a.model = ModelBuilder{}
                  .slot({-0.5f, 0.85f, -0.34f}, {0.5f, 1.95f, 0.34f}, 1)                     // stone torso
                  .slot({-0.52f, 1.75f, -0.36f}, {0.52f, 1.98f, 0.36f}, 2)                   // moss mantle
                  .slot({-0.3f, 1.9f, -0.32f}, {0.3f, 2.3f, 0.2f}, 1, Bone::Head, head)       // head
                  .slot({-0.31f, 2.22f, -0.33f}, {0.31f, 2.32f, 0.21f}, 2, Bone::Head, head)  // mossy cap
                  .eyes(2.12f, -0.325f, 0.24f, 0.08f, Bone::Head, head, eye, 0.8f)
                  .box({-0.06f, 2.32f, -0.08f}, {0.06f, 2.42f, 0.04f}, moss, Bone::Head, head)  // flower stem
                  .box({-0.1f, 2.42f, -0.12f}, {0.1f, 2.48f, 0.08f}, petal, Bone::Head, head)   // flower
                  .slot({-0.78f, 0.5f, -0.2f}, {-0.5f, 1.9f, 0.2f}, 1, Bone::ArmLeft, {-0.64f, 1.8f, 0.0f})
                  .slot({0.5f, 0.5f, -0.2f}, {0.78f, 1.9f, 0.2f}, 1, Bone::ArmRight, {0.64f, 1.8f, 0.0f})
                  .slot({-0.4f, 0.0f, -0.22f}, {-0.08f, 0.85f, 0.22f}, 3, Bone::LegFrontLeft, {-0.24f, 0.85f, 0.0f})
                  .slot({0.08f, 0.0f, -0.22f}, {0.4f, 0.85f, 0.22f}, 3, Bone::LegFrontRight, {0.24f, 0.85f, 0.0f})
                  .build();
    // Stone, moss, legs: grey granite in most towns, sandstone and slate looks for variety.
    a.model.palettes = {{rgba(150, 150, 140), moss, rgba(120, 118, 110)},
                        {rgba(206, 184, 140), rgba(140, 170, 90), rgba(176, 152, 110)},
                        {rgba(96, 102, 112), rgba(90, 140, 96), rgba(78, 82, 92)}};
    return a;
}

// ---- Hell (first hostile; Diablo-style monsters follow this pattern) ----------

ArchetypeDesc ashImp() {
    ArchetypeDesc a;
    a.name = "ash_imp";
    a.kind = net::EntityKind::Monster;
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Hostile;
    a.fireproof = true;
    a.halfWidth = 0.3f;
    a.height = 1.2f;
    a.walkSpeed = 1.6f;
    a.runSpeed = 4.2f;
    a.maxHealth = 12;
    a.senseRadius = 18.0f;
    a.attackReach = 1.6f;
    a.attackDamage = 3;
    a.attackCooldown = 1.2f;
    a.behaviours = weights({{Behaviour::Idle, 0.6f}, {Behaviour::Wander, 0.8f}, {Behaviour::Hunt, 1.5f},
                            {Behaviour::Attack, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Monster, {Stratum::Hell}, {}, 1, 3, 1.0f);
    r.needsCover = true;
    a.spawns = {r};
    const u32 skin = rgba(74, 52, 50), horn = rgba(220, 210, 190), ember = rgba(255, 120, 40);
    Model m = humanoid(1, 1, 1, 0.72f);
    m.palettes = {{skin, skin, rgba(50, 36, 36)}};
    for (ModelPart& p : m.parts) // glowing eyes, no smile
        if (p.color == kEye)
            p.color = ember, p.emissive = 1.0f;
        else if (p.color == kEyeShine || p.color == rgba(200, 110, 110))
            p.color = skin;
    const vec3 head(0.0f, 1.2f, 0.0f);
    m.parts.push_back({{-0.26f, 1.72f, -0.1f}, {-0.16f, 1.95f, 0.0f}, head, horn, Bone::Head, 0, 0.0f});
    m.parts.push_back({{0.16f, 1.72f, -0.1f}, {0.26f, 1.95f, 0.0f}, head, horn, Bone::Head, 0, 0.0f});
    m.parts.push_back({{-0.03f, 0.6f, 0.13f}, {0.03f, 0.66f, 0.55f}, {0.0f, 0.63f, 0.13f}, skin, Bone::Tail, 0, 0.0f});
    a.model = std::move(m);
    return a;
}

// ---- Farm (appended after the first roster; wire ids are append-only) --------

ArchetypeDesc chicken() {
    ArchetypeDesc a;
    a.name = "chicken";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Skittish;
    a.halfWidth = 0.18f;
    a.height = 0.5f;
    a.walkSpeed = 1.0f;
    a.runSpeed = 2.8f;
    a.maxHealth = 4;
    a.fearRadius = 2.5f;
    a.wanderRadius = 8.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.6f}, {Behaviour::Wander, 0.9f}, {Behaviour::Graze, 1.0f},
                            {Behaviour::Flee, 0.8f}});
    SpawnRule grass = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass"}, 2, 4, 0.5f);
    grass.needsSky = true;
    grass.biomes = {Biome::Meadow, Biome::FlowerField, Biome::Savanna, Biome::Jungle};
    a.spawns = {grass}; // towns also keep a few at the plaza (CreatureSystem settlements)
    const vec3 head(0.0f, 0.3f, -0.1f);
    a.model = ModelBuilder{}
                  .slot({-0.1f, 0.1f, -0.1f}, {0.1f, 0.26f, 0.16f}, 1)                       // body
                  .slot({-0.07f, 0.24f, -0.17f}, {0.07f, 0.42f, -0.03f}, 1, Bone::Head, head) // neck + head
                  .box({-0.03f, 0.42f, -0.14f}, {0.03f, 0.48f, -0.07f}, rgba(216, 50, 44), Bone::Head, head) // comb
                  .box({-0.03f, 0.31f, -0.23f}, {0.03f, 0.35f, -0.17f}, rgba(242, 161, 42), Bone::Head, head) // beak
                  .eyes(0.37f, -0.175f, 0.09f, 0.04f, Bone::Head, head)
                  .slot({-0.13f, 0.13f, -0.06f}, {-0.1f, 0.23f, 0.1f}, 2, Bone::WingLeft, {-0.1f, 0.23f, 0.0f})
                  .slot({0.1f, 0.13f, -0.06f}, {0.13f, 0.23f, 0.1f}, 2, Bone::WingRight, {0.1f, 0.23f, 0.0f})
                  .slot({-0.06f, 0.2f, 0.16f}, {0.06f, 0.32f, 0.22f}, 1, Bone::Tail, {0.0f, 0.24f, 0.16f})
                  .box({-0.07f, 0.0f, -0.03f}, {-0.04f, 0.1f, 0.0f}, rgba(242, 161, 42), Bone::LegBackLeft, {-0.055f, 0.1f, -0.015f})
                  .box({0.04f, 0.0f, -0.03f}, {0.07f, 0.1f, 0.0f}, rgba(242, 161, 42), Bone::LegBackRight, {0.055f, 0.1f, -0.015f})
                  .build();
    a.model.palettes = {{rgba(244, 241, 234), rgba(220, 214, 204), rgba(244, 241, 234)}};
    return a;
}

// ---- Cave monsters (combat; appended, wire ids are append-only) -------------
// The descent gets meaner layer by layer: gloomlings skulk in stone caves,
// bone knights guard the deep, ash imps burn in hell.

// Monsters spawn only where light is at most this (Minecraft's rule of thumb:
// a torch every few blocks keeps an area safe).
constexpr u8 kMonsterMaxLight = 7;

// Recolours a humanoid's face into a monster's: glowing eyes, no smile.
void monsterFace(Model& m, u32 skin, u32 eye) {
    for (ModelPart& p : m.parts)
        if (p.color == kEye)
            p.color = eye, p.emissive = 1.0f;
        else if (p.color == kEyeShine || p.color == rgba(200, 110, 110))
            p.color = skin;
}

ArchetypeDesc gloomling() {
    ArchetypeDesc a;
    a.name = "gloomling";
    a.kind = net::EntityKind::Monster;
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Hostile;
    a.halfWidth = 0.25f;
    a.height = 0.95f;
    a.walkSpeed = 1.8f;
    a.runSpeed = 4.0f;
    a.maxHealth = 8;
    a.senseRadius = 14.0f;
    a.attackReach = 1.4f;
    a.attackDamage = 2;
    a.attackCooldown = 1.0f;
    a.attackKnockback = 3.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.6f}, {Behaviour::Wander, 0.8f}, {Behaviour::Hunt, 1.5f},
                            {Behaviour::Attack, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Monster, {Stratum::Stone}, {}, 2, 4, 1.0f);
    r.needsCover = true;
    r.maxLight = kMonsterMaxLight; // torch-lit tunnels stay safe
    a.spawns = {r};
    const u32 skin = rgba(92, 84, 118), rag = rgba(70, 58, 52), eye = rgba(255, 214, 90);
    Model m = humanoid(1, 2, 3, 0.55f);
    m.palettes = {{skin, rag, rgba(52, 44, 40)}, {rgba(78, 96, 92), rag, rgba(52, 44, 40)}};
    monsterFace(m, skin, eye);
    const vec3 head(0.0f, 1.2f, 0.0f);
    // Big pointed ears and a little bone club in the right hand.
    m.parts.push_back({{-0.46f, 1.44f, -0.04f}, {-0.26f, 1.56f, 0.04f}, head, 0, Bone::Head, 1, 0.0f});
    m.parts.push_back({{0.26f, 1.44f, -0.04f}, {0.46f, 1.56f, 0.04f}, head, 0, Bone::Head, 1, 0.0f});
    m.parts.push_back({{0.25f, 0.5f, -0.5f}, {0.33f, 0.62f, 0.02f}, {0.29f, 1.14f, 0.0f}, rgba(226, 216, 190),
                       Bone::ArmRight, 0, 0.0f});
    a.model = std::move(m);
    return a;
}

ArchetypeDesc boneKnight() {
    ArchetypeDesc a;
    a.name = "bone_knight";
    a.kind = net::EntityKind::Monster;
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Hostile;
    a.halfWidth = 0.3f;
    a.height = 1.8f;
    a.walkSpeed = 1.3f;
    a.runSpeed = 3.2f;
    a.maxHealth = 24;
    a.senseRadius = 16.0f;
    a.attackReach = 1.9f;
    a.attackDamage = 4;
    a.attackCooldown = 1.5f;
    a.attackKnockback = 6.0f;
    a.knockbackResistance = 0.5f;
    a.behaviours = weights({{Behaviour::Idle, 0.8f}, {Behaviour::Wander, 0.6f}, {Behaviour::Hunt, 1.5f},
                            {Behaviour::Attack, 2.0f}});
    SpawnRule r = rule(SpawnCategory::Monster, {Stratum::Deep}, {}, 1, 2, 1.0f);
    r.needsCover = true;
    r.maxLight = kMonsterMaxLight;
    a.spawns = {r};
    const u32 bone = rgba(226, 218, 196), mail = rgba(92, 96, 104), eye = rgba(255, 70, 50);
    Model m = humanoid(1, 2, 3, 1.04f);
    m.palettes = {{bone, mail, bone}, {bone, rgba(110, 70, 52), bone}};
    monsterFace(m, bone, eye);
    const vec3 head(0.0f, 1.2f, 0.0f);
    const u32 iron = rgba(70, 74, 82);
    // Helm with a crest, a rusted blade and a round shield.
    m.parts.push_back({{-0.28f, 1.56f, -0.28f}, {0.28f, 1.76f, 0.28f}, head, iron, Bone::Head, 0, 0.0f});
    m.parts.push_back({{-0.03f, 1.76f, -0.2f}, {0.03f, 1.9f, 0.24f}, head, rgba(150, 40, 36), Bone::Head, 0, 0.0f});
    m.parts.push_back({{0.26f, 0.62f, -0.85f}, {0.32f, 0.72f, -0.05f}, {0.29f, 1.14f, 0.0f}, rgba(160, 150, 140),
                       Bone::ArmRight, 0, 0.0f});
    m.parts.push_back({{-0.42f, 0.66f, -0.3f}, {-0.36f, 1.12f, 0.16f}, {-0.29f, 1.14f, 0.0f}, rgba(96, 64, 44),
                       Bone::ArmLeft, 0, 0.0f});
    a.model = std::move(m);
    return a;
}

// ---- Surface at night ------------------------------------------------------
// They come out after dusk anywhere dark on the surface. Spooky but still in
// the storybook style: soft silhouettes, big glowing eyes, no gore.

// A night spawn on the surface: dark (no torches nearby) and only after dusk.
SpawnRule nightRule(u8 gmin, u8 gmax, f32 weight) {
    SpawnRule r = rule(SpawnCategory::Monster, {Stratum::Surface}, {}, gmin, gmax, weight);
    r.nightOnly = true;
    r.maxLight = kMonsterMaxLight;
    return r;
}

// Shade: a hooded wisp of dusk in a tattered cloak that shambles after
// players. Burns away in sunlight unless it finds shade or water.
ArchetypeDesc shade() {
    ArchetypeDesc a;
    a.name = "shade";
    a.kind = net::EntityKind::Monster;
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Hostile;
    a.halfWidth = 0.3f;
    a.height = 1.75f;
    a.walkSpeed = 1.1f;
    a.runSpeed = 2.7f;
    a.maxHealth = 20;
    a.senseRadius = 18.0f;
    a.attackReach = 1.6f;
    a.attackDamage = 3;
    a.attackCooldown = 1.2f;
    a.attackKnockback = 4.0f;
    a.daylight = DaylightReaction::Burn;
    a.behaviours = weights({{Behaviour::Idle, 0.6f}, {Behaviour::Wander, 0.7f}, {Behaviour::Hunt, 1.5f},
                            {Behaviour::Attack, 2.0f}});
    a.spawns = {nightRule(1, 3, 1.0f)};
    const u32 skin = rgba(58, 52, 96), cloak = rgba(40, 38, 70), eye = rgba(170, 240, 255);
    Model m = humanoid(1, 2, 3, 1.0f);
    m.palettes = {{skin, cloak, rgba(30, 28, 52)}, {rgba(52, 70, 92), rgba(36, 48, 66), rgba(26, 34, 48)},
                  {rgba(76, 56, 96), rgba(52, 36, 70), rgba(34, 26, 48)}};
    monsterFace(m, skin, eye);
    const vec3 head(0.0f, 1.2f, 0.0f);
    // A pointed hood over the head, a ragged hem and wisps trailing behind.
    m.parts.push_back({{-0.3f, 1.5f, -0.22f}, {0.3f, 1.78f, 0.3f}, head, 0, Bone::Head, 2, 0.0f});
    m.parts.push_back({{-0.12f, 1.78f, -0.02f}, {0.12f, 1.92f, 0.22f}, head, 0, Bone::Head, 2, 0.0f});
    m.parts.push_back({{-0.3f, 1.2f, 0.26f}, {0.3f, 1.62f, 0.32f}, head, 0, Bone::Head, 2, 0.0f});
    m.parts.push_back({{-0.26f, 0.5f, -0.15f}, {0.26f, 0.66f, 0.15f}, vec3(0.0f), 0, Bone::Body, 2, 0.0f});
    m.parts.push_back({{-0.08f, 0.9f, 0.14f}, {0.08f, 1.04f, 0.36f}, {0.0f, 0.97f, 0.14f}, rgba(120, 130, 190),
                       Bone::Tail, 0, 0.35f});
    m.parts.push_back({{-0.05f, 0.72f, 0.2f}, {0.05f, 0.8f, 0.44f}, {0.0f, 0.76f, 0.2f}, rgba(120, 130, 190),
                       Bone::Tail, 0, 0.35f});
    a.model = std::move(m);
    return a;
}

// Bramble hound: a low, quick hound of thorns and moss that hunts in small
// packs. It does not burn; at dawn the pack slips away into the undergrowth.
ArchetypeDesc brambleHound() {
    ArchetypeDesc a;
    a.name = "bramble_hound";
    a.kind = net::EntityKind::Monster;
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Hostile;
    a.halfWidth = 0.35f;
    a.height = 0.8f;
    a.bodyRadius = 0.45f;
    a.walkSpeed = 2.0f;
    a.runSpeed = 5.2f;
    a.jumpVelocity = 8.6f;
    a.maxHealth = 12;
    a.thinkHz = 5.0f;
    a.senseRadius = 20.0f;
    a.attackReach = 1.5f;
    a.attackDamage = 2;
    a.attackCooldown = 0.8f;
    a.attackKnockback = 3.0f;
    a.daylight = DaylightReaction::Fade;
    a.behaviours = weights({{Behaviour::Idle, 0.4f}, {Behaviour::Wander, 1.0f}, {Behaviour::Hunt, 1.6f},
                            {Behaviour::Attack, 2.0f}});
    a.spawns = {nightRule(2, 3, 0.6f)};
    const vec3 head(0.0f, 0.62f, -0.42f);
    const u32 thorn = rgba(214, 196, 150), eye = rgba(255, 190, 70);
    a.model = ModelBuilder{}
                  .slot({-0.22f, 0.32f, -0.48f}, {0.22f, 0.68f, 0.42f}, 1)                    // body
                  .slot({-0.18f, 0.66f, -0.3f}, {0.18f, 0.74f, 0.3f}, 2)                      // mossy back
                  .slot({-0.18f, 0.42f, -0.8f}, {0.18f, 0.74f, -0.44f}, 1, Bone::Head, head)  // head
                  .slot({-0.1f, 0.42f, -0.94f}, {0.1f, 0.58f, -0.78f}, 3, Bone::Head, head)   // snout
                  .box({-0.03f, 0.53f, -0.95f}, {0.03f, 0.58f, -0.94f}, kEye, Bone::Head, head)
                  .eyes(0.64f, -0.805f, 0.2f, 0.08f, Bone::Head, head, eye, 1.0f)
                  .slot({-0.2f, 0.72f, -0.58f}, {-0.1f, 0.86f, -0.5f}, 2, Bone::Head, head)   // ears
                  .slot({0.1f, 0.72f, -0.58f}, {0.2f, 0.86f, -0.5f}, 2, Bone::Head, head)
                  .slot({-0.05f, 0.58f, 0.4f}, {0.05f, 0.68f, 0.7f}, 2, Bone::Tail, {0.0f, 0.63f, 0.4f})
                  .legs(0.14f, -0.34f, 0.3f, 0.36f, 0.06f, 0, 3)
                  .build();
    // Thorns along the spine.
    for (f32 z : {-0.24f, -0.04f, 0.16f, 0.34f})
        a.model.parts.push_back({{-0.03f, 0.74f, z - 0.03f}, {0.03f, 0.86f, z + 0.03f}, vec3(0.0f), thorn,
                                 Bone::Body, 0, 0.0f});
    a.model.palettes = {{rgba(62, 70, 52), rgba(86, 112, 64), rgba(44, 46, 38)},
                        {rgba(70, 58, 50), rgba(104, 92, 60), rgba(48, 40, 36)}};
    return a;
}

// ---- Hell fortresses and the final boss (workstream M, Phase 4) -------------

// Armoured guard of the hell fortresses: slow, heavy, hits hard.
ArchetypeDesc cinderKnight() {
    ArchetypeDesc a;
    a.name = "cinder_knight";
    a.kind = net::EntityKind::Monster;
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Hostile;
    a.fireproof = true;
    a.halfWidth = 0.35f;
    a.height = 2.1f;
    a.walkSpeed = 1.2f;
    a.runSpeed = 3.4f;
    a.maxHealth = 36;
    a.senseRadius = 20.0f;
    a.attackReach = 2.1f;
    a.attackDamage = 6;
    a.attackCooldown = 1.6f;
    a.attackKnockback = 7.0f;
    a.knockbackResistance = 0.6f;
    a.behaviours = weights({{Behaviour::Idle, 0.8f}, {Behaviour::Wander, 0.5f}, {Behaviour::Hunt, 1.5f},
                            {Behaviour::Attack, 2.0f}});
    // Walks the fortress halls (their spawners make most of them).
    SpawnRule r = rule(SpawnCategory::Monster, {Stratum::Hell}, {"hell_brick", "cracked_hell_brick"}, 1, 2, 2.0f);
    r.needsCover = true;
    a.spawns = {r};
    const u32 char_ = rgba(46, 38, 40), plate = rgba(58, 52, 58), ember = rgba(255, 132, 40);
    Model m = humanoid(1, 2, 3, 1.2f);
    m.palettes = {{char_, plate, char_}, {char_, rgba(86, 40, 34), char_}};
    monsterFace(m, char_, ember);
    const vec3 head(0.0f, 1.2f, 0.0f);
    // Visored helm with glowing slits, pauldrons and a glowing greatsword.
    m.parts.push_back({{-0.29f, 1.2f, -0.29f}, {0.29f, 1.8f, 0.29f}, head, plate, Bone::Head, 0, 0.0f});
    m.parts.push_back({{-0.2f, 1.42f, -0.3f}, {0.2f, 1.46f, -0.29f}, head, ember, Bone::Head, 0, 1.0f});
    m.parts.push_back({{-0.42f, 1.06f, -0.16f}, {-0.2f, 1.24f, 0.16f}, {-0.29f, 1.14f, 0.0f}, plate, Bone::ArmLeft, 0, 0.0f});
    m.parts.push_back({{0.2f, 1.06f, -0.16f}, {0.42f, 1.24f, 0.16f}, {0.29f, 1.14f, 0.0f}, plate, Bone::ArmRight, 0, 0.0f});
    m.parts.push_back({{0.26f, 0.64f, -1.15f}, {0.33f, 0.74f, -0.05f}, {0.29f, 1.14f, 0.0f}, ember, Bone::ArmRight, 0, 0.8f});
    a.model = std::move(m);
    return a;
}

// The Hollow King, the final boss at the bottom of hell. Never spawns on its
// own: the Sim makes it when a player enters its lair (dc/sim/boss.hpp) and
// adds its fireballs, summons and slams.
ArchetypeDesc hollowKing() {
    ArchetypeDesc a;
    a.name = "hollow_king";
    a.kind = net::EntityKind::Monster;
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Hostile;
    a.fireproof = true;
    a.halfWidth = 0.9f;
    a.height = 4.2f;
    a.bodyRadius = 1.1f;
    a.walkSpeed = 1.4f;
    a.runSpeed = 2.8f;
    a.jumpVelocity = 9.0f;
    a.turnRate = 3.0f;
    a.maxHealth = 400;
    a.thinkHz = 6.0f;
    a.wanderRadius = 6.0f;
    a.senseRadius = 48.0f;
    a.attackReach = 3.4f;
    // Eased after the blind playtest (2026-12-16): 9 every 1.8 s beat full hellfire.
    a.attackDamage = 7;
    a.attackCooldown = 2.0f;
    a.attackKnockback = 9.0f;
    a.knockbackResistance = 0.95f;
    a.behaviours = weights({{Behaviour::Idle, 0.4f}, {Behaviour::Hunt, 2.0f}, {Behaviour::Attack, 2.5f}});
    const u32 husk = rgba(40, 30, 34), robe = rgba(92, 22, 30), robeDark = rgba(52, 14, 20);
    const u32 gold = rgba(214, 168, 64), ember = rgba(255, 110, 30), flame = rgba(255, 180, 60);
    Model m = humanoid(1, 2, 3, 2.4f);
    m.palettes = {{husk, robe, robeDark}};
    monsterFace(m, husk, ember);
    const vec3 head(0.0f, 1.2f, 0.0f);
    // A hollow face: the head is dark, the eyes and a jagged mouth burn.
    m.parts.push_back({{-0.12f, 1.28f, -0.266f}, {0.12f, 1.32f, -0.262f}, head, ember, Bone::Head, 0, 1.0f});
    // Crown: a gold band with five spikes.
    m.parts.push_back({{-0.28f, 1.7f, -0.28f}, {0.28f, 1.78f, 0.28f}, head, gold, Bone::Head, 0, 0.2f});
    for (f32 x : {-0.22f, -0.11f, 0.0f, 0.11f, 0.22f}) {
        const f32 tall = x == 0.0f ? 0.16f : 0.1f;
        m.parts.push_back({{x - 0.03f, 1.78f, -0.29f}, {x + 0.03f, 1.78f + tall, -0.23f}, head, gold, Bone::Head, 0, 0.2f});
    }
    // Horns curling up from the temples.
    m.parts.push_back({{-0.36f, 1.5f, -0.06f}, {-0.26f, 1.6f, 0.04f}, head, rgba(220, 206, 180), Bone::Head, 0, 0.0f});
    m.parts.push_back({{-0.42f, 1.58f, -0.05f}, {-0.34f, 1.84f, 0.03f}, head, rgba(220, 206, 180), Bone::Head, 0, 0.0f});
    m.parts.push_back({{0.26f, 1.5f, -0.06f}, {0.36f, 1.6f, 0.04f}, head, rgba(220, 206, 180), Bone::Head, 0, 0.0f});
    m.parts.push_back({{0.34f, 1.58f, -0.05f}, {0.42f, 1.84f, 0.03f}, head, rgba(220, 206, 180), Bone::Head, 0, 0.0f});
    // A long robe over the legs, a burning heart and burning hands.
    m.parts.push_back({{-0.25f, 0.05f, -0.16f}, {0.25f, 0.66f, 0.16f}, vec3(0.0f), robeDark, Bone::Body, 0, 0.0f});
    m.parts.push_back({{-0.08f, 0.86f, -0.14f}, {0.08f, 1.0f, -0.13f}, vec3(0.0f), flame, Bone::Body, 0, 1.0f});
    m.parts.push_back({{-0.37f, 0.62f, -0.09f}, {-0.21f, 0.72f, 0.09f}, {-0.29f, 1.14f, 0.0f}, flame, Bone::ArmLeft, 0, 1.0f});
    m.parts.push_back({{0.21f, 0.62f, -0.09f}, {0.37f, 0.72f, 0.09f}, {0.29f, 1.14f, 0.0f}, flame, Bone::ArmRight, 0, 1.0f});
    a.model = std::move(m);
    return a;
}

} // namespace


namespace {

// ---- Husbandry (workstream J; appended, wire ids are append-only) ---------
// Farm animals to breed, shear and milk, and two companions to tame.

// Wool colours: the sheep's variant, the cloth its shearing drops and the dye
// that turns it that colour share one index.
constexpr const char* kWoolNames[] = {"white", "red", "blue", "yellow", "pink", "purple", "green", "black"};
constexpr u32 kWool[] = {rgba(246, 243, 236), rgba(214, 78, 72), rgba(78, 116, 204), rgba(244, 208, 82),
                         rgba(246, 166, 196), rgba(150, 98, 196), rgba(104, 160, 78), rgba(52, 48, 56)};

ArchetypeDesc sheep() {
    ArchetypeDesc a;
    a.name = "sheep";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Docile;
    a.halfWidth = 0.32f;
    a.height = 0.95f;
    a.bodyRadius = 0.4f;
    a.walkSpeed = 1.1f;
    a.runSpeed = 3.2f;
    a.maxHealth = 8;
    a.wanderRadius = 10.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.7f}, {Behaviour::Wander, 0.8f}, {Behaviour::Graze, 1.2f},
                            {Behaviour::Flee, 1.0f}, {Behaviour::Escape, 1.0f}});
    SpawnRule r = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass", "snowy_grass"}, 2, 4, 0.9f);
    r.needsSky = true;
    r.biomes = {Biome::Meadow, Biome::FlowerField, Biome::CherryGrove, Biome::SnowyPlains, Biome::Taiga};
    a.spawns = {r};
    const vec3 head(0.0f, 0.75f, -0.36f);
    const u32 skin = rgba(238, 214, 190), face = rgba(250, 230, 214), hoof = rgba(96, 78, 70);
    a.model = ModelBuilder{}
                  .box({-0.22f, 0.42f, -0.36f}, {0.22f, 0.74f, 0.36f}, skin)                 // shorn body
                  .slot({-0.3f, 0.36f, -0.42f}, {0.3f, 0.86f, 0.42f}, 1)                     // fleece
                  .box({-0.15f, 0.6f, -0.62f}, {0.15f, 0.9f, -0.36f}, face, Bone::Head, head) // head
                  .box({-0.08f, 0.62f, -0.66f}, {0.08f, 0.72f, -0.6f}, rgba(240, 170, 170), Bone::Head, head) // nose
                  .eyes(0.79f, -0.625f, 0.15f, 0.07f, Bone::Head, head)
                  .slot({-0.17f, 0.84f, -0.58f}, {0.17f, 0.96f, -0.4f}, 1, Bone::Head, head) // woolly cap
                  .box({-0.25f, 0.78f, -0.52f}, {-0.15f, 0.84f, -0.44f}, face, Bone::Head, head) // ears
                  .box({0.15f, 0.78f, -0.52f}, {0.25f, 0.84f, -0.44f}, face, Bone::Head, head)
                  .slot({-0.07f, 0.66f, 0.42f}, {0.07f, 0.8f, 0.5f}, 1, Bone::Tail, {0.0f, 0.76f, 0.42f})
                  .legs(0.15f, -0.26f, 0.26f, 0.42f, 0.06f, skin)
                  .build();
    for (ModelPart& p : a.model.parts)
        if (p.paletteSlot == 1)
            p.fleece = true; // shears take the coat, cap and tail tuft
    for (ModelPart& p : a.model.parts)
        if (p.bone >= Bone::LegFrontLeft && p.bone <= Bone::LegBackRight)
            p.color = hoof;
    for (u32 c : kWool)
        a.model.palettes.push_back({c, c, c});
    Husbandry& h = a.husbandry;
    h.breedItems = {"wheat"};
    h.growSeconds = 1200.0f;
    for (const char* n : kWoolNames) {
        h.shearItems.push_back(std::string("cloth_") + n);
        h.dyeItems.push_back(std::string(n) + "_dye");
    }
    h.regrowSeconds = 90.0f;
    return a;
}

ArchetypeDesc cow() {
    ArchetypeDesc a;
    a.name = "cow";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Docile;
    a.halfWidth = 0.42f;
    a.height = 1.3f;
    a.bodyRadius = 0.5f;
    a.walkSpeed = 1.0f;
    a.runSpeed = 3.0f;
    a.maxHealth = 10;
    a.wanderRadius = 10.0f;
    a.knockbackResistance = 0.3f;
    a.behaviours = weights({{Behaviour::Idle, 0.8f}, {Behaviour::Wander, 0.7f}, {Behaviour::Graze, 1.3f},
                            {Behaviour::Flee, 1.0f}, {Behaviour::Escape, 1.0f}});
    SpawnRule r = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass"}, 2, 3, 0.8f);
    r.needsSky = true;
    r.biomes = {Biome::Meadow, Biome::FlowerField, Biome::Forest, Biome::Savanna, Biome::Swamp};
    a.spawns = {r};
    const vec3 head(0.0f, 1.05f, -0.5f);
    const u32 horn = rgba(238, 228, 204), muzzle = rgba(240, 180, 172), hoof = rgba(70, 56, 50);
    a.model = ModelBuilder{}
                  .slot({-0.32f, 0.55f, -0.55f}, {0.32f, 1.12f, 0.55f}, 1)                       // body
                  .slot({-0.2f, 0.95f, -0.25f}, {0.12f, 1.13f, 0.12f}, 2)                         // patches
                  .slot({0.1f, 0.7f, 0.15f}, {0.33f, 0.98f, 0.45f}, 2)
                  .slot({-0.33f, 0.62f, -0.4f}, {-0.2f, 0.9f, -0.1f}, 2)
                  .slot({-0.2f, 0.88f, -0.85f}, {0.2f, 1.26f, -0.5f}, 1, Bone::Head, head)        // head
                  .slot({-0.21f, 1.1f, -0.8f}, {0.0f, 1.27f, -0.6f}, 2, Bone::Head, head)          // face patch
                  .box({-0.15f, 0.86f, -0.93f}, {0.15f, 1.02f, -0.84f}, muzzle, Bone::Head, head)  // muzzle
                  .box({-0.09f, 0.94f, -0.935f}, {-0.05f, 0.98f, -0.93f}, rgba(150, 90, 90), Bone::Head, head)
                  .box({0.05f, 0.94f, -0.935f}, {0.09f, 0.98f, -0.93f}, rgba(150, 90, 90), Bone::Head, head)
                  .eyes(1.12f, -0.855f, 0.2f, 0.08f, Bone::Head, head)
                  .box({-0.27f, 1.22f, -0.72f}, {-0.2f, 1.34f, -0.65f}, horn, Bone::Head, head)   // horns
                  .box({0.2f, 1.22f, -0.72f}, {0.27f, 1.34f, -0.65f}, horn, Bone::Head, head)
                  .box({-0.32f, 1.12f, -0.62f}, {-0.2f, 1.18f, -0.55f}, rgba(120, 90, 70), Bone::Head, head) // ears
                  .box({0.2f, 1.12f, -0.62f}, {0.32f, 1.18f, -0.55f}, rgba(120, 90, 70), Bone::Head, head)
                  .box({-0.12f, 0.5f, 0.05f}, {0.12f, 0.58f, 0.3f}, muzzle)                       // udder
                  .slot({-0.04f, 0.6f, 0.55f}, {0.04f, 1.05f, 0.6f}, 1, Bone::Tail, {0.0f, 1.05f, 0.55f})
                  .legs(0.2f, -0.38f, 0.38f, 0.58f, 0.08f, hoof, 1)
                  .build();
    for (ModelPart& p : a.model.parts)
        if (p.bone >= Bone::LegFrontLeft && p.bone <= Bone::LegBackRight)
            p.min.y = 0.1f; // hooves below
    for (const vec3 at : {vec3(-0.2f, 0, -0.38f), vec3(0.2f, 0, -0.38f), vec3(-0.2f, 0, 0.38f), vec3(0.2f, 0, 0.38f)}) {
        const Bone b = at.z < 0 ? (at.x < 0 ? Bone::LegFrontLeft : Bone::LegFrontRight)
                                : (at.x < 0 ? Bone::LegBackLeft : Bone::LegBackRight);
        a.model.parts.push_back({at + vec3(-0.085f, 0.0f, -0.085f), at + vec3(0.085f, 0.1f, 0.085f),
                                 vec3(at.x, 0.58f, at.z), hoof, b, 0, 0.0f});
    }
    a.model.palettes = {{rgba(246, 240, 228), rgba(70, 58, 54), rgba(0, 0, 0)},     // black and white
                        {rgba(170, 104, 66), rgba(246, 238, 222), rgba(0, 0, 0)},   // brown and white
                        {rgba(226, 190, 130), rgba(196, 150, 96), rgba(0, 0, 0)}};  // golden
    Husbandry& h = a.husbandry;
    h.breedItems = {"wheat"};
    h.milkFrom = "copper_bucket";
    h.milkInto = "milk_bucket";
    return a;
}

// Foxes: shy hunters of the cold woods. Win one over with berries or meat and
// it follows you, sits on command and goes for whatever fights you.
ArchetypeDesc fox() {
    ArchetypeDesc a;
    a.name = "fox";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Docile;
    a.halfWidth = 0.22f;
    a.height = 0.6f;
    a.walkSpeed = 1.6f;
    a.runSpeed = 5.5f;
    a.maxHealth = 12;
    a.attackReach = 1.4f;
    a.attackDamage = 4;
    a.attackCooldown = 0.8f;
    a.attackKnockback = 3.0f;
    a.wanderRadius = 12.0f;
    a.behaviours = weights({{Behaviour::Idle, 0.6f}, {Behaviour::Wander, 1.0f}, {Behaviour::Graze, 0.4f},
                            {Behaviour::Flee, 1.0f}, {Behaviour::Escape, 1.0f}});
    SpawnRule r = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass", "podzol", "snowy_grass", "snow"}, 1, 2, 0.5f);
    r.needsSky = true;
    r.biomes = {Biome::Taiga, Biome::SnowyPlains, Biome::Forest, Biome::BirchForest};
    a.spawns = {r};
    const vec3 head(0.0f, 0.42f, -0.24f);
    const u32 dark = rgba(52, 40, 40);
    a.model = ModelBuilder{}
                  .slot({-0.15f, 0.22f, -0.28f}, {0.15f, 0.46f, 0.26f}, 1)                         // body
                  .slot({-0.1f, 0.21f, -0.26f}, {0.1f, 0.3f, -0.05f}, 2)                           // chest
                  .slot({-0.14f, 0.3f, -0.5f}, {0.14f, 0.56f, -0.24f}, 1, Bone::Head, head)        // head
                  .slot({-0.07f, 0.3f, -0.62f}, {0.07f, 0.42f, -0.48f}, 2, Bone::Head, head)       // snout
                  .box({-0.025f, 0.38f, -0.63f}, {0.025f, 0.42f, -0.62f}, dark, Bone::Head, head)  // nose
                  .eyes(0.48f, -0.505f, 0.14f, 0.055f, Bone::Head, head)
                  .slot({-0.14f, 0.56f, -0.36f}, {-0.05f, 0.68f, -0.3f}, 1, Bone::Head, head)      // ears
                  .slot({0.05f, 0.56f, -0.36f}, {0.14f, 0.68f, -0.3f}, 1, Bone::Head, head)
                  .slot({-0.08f, 0.24f, 0.26f}, {0.08f, 0.4f, 0.56f}, 1, Bone::Tail, {0.0f, 0.36f, 0.26f}) // brush
                  .slot({-0.06f, 0.25f, 0.56f}, {0.06f, 0.37f, 0.64f}, 2, Bone::Tail, {0.0f, 0.36f, 0.26f})
                  .legs(0.09f, -0.18f, 0.18f, 0.24f, 0.04f, dark)
                  .build();
    a.model.palettes = {{rgba(232, 126, 54), rgba(250, 244, 234), rgba(0, 0, 0)},  // red fox
                        {rgba(240, 240, 246), rgba(226, 232, 244), rgba(0, 0, 0)}}; // snow fox
    Husbandry& h = a.husbandry;
    h.tameItems = {"glowberry", "raw_chicken", "raw_rabbit"};
    h.tameChance = 0.34f;
    h.breedItems = {"glowberry", "raw_chicken", "raw_rabbit", "cooked_chicken", "cooked_rabbit"};
    h.guards = true;
    return a;
}

// Cats: town strays. Tame one with fish and it follows you home.
ArchetypeDesc cat() {
    ArchetypeDesc a;
    a.name = "cat";
    a.locomotion = Locomotion::Walker;
    a.temperament = Temperament::Docile;
    a.halfWidth = 0.18f;
    a.height = 0.5f;
    a.walkSpeed = 1.3f;
    a.runSpeed = 4.5f;
    a.maxHealth = 10;
    a.wanderRadius = 8.0f;
    a.behaviours = weights({{Behaviour::Idle, 1.0f}, {Behaviour::Wander, 0.8f}, {Behaviour::Graze, 0.3f},
                            {Behaviour::Flee, 1.0f}, {Behaviour::Escape, 1.0f}});
    SpawnRule r = rule(SpawnCategory::Ground, {Stratum::Surface}, {"grass"}, 1, 1, 0.15f);
    r.needsSky = true;
    r.biomes = {Biome::Meadow, Biome::FlowerField};
    a.spawns = {r}; // and one stray in every town (CreatureSystem settlements)
    const vec3 head(0.0f, 0.34f, -0.2f);
    a.model = ModelBuilder{}
                  .slot({-0.11f, 0.17f, -0.22f}, {0.11f, 0.36f, 0.22f}, 1)                         // body
                  .slot({-0.08f, 0.33f, -0.2f}, {0.08f, 0.37f, 0.18f}, 2)                          // stripe
                  .slot({-0.13f, 0.26f, -0.42f}, {0.13f, 0.48f, -0.2f}, 1, Bone::Head, head)       // head
                  .slot({-0.06f, 0.26f, -0.45f}, {0.06f, 0.33f, -0.41f}, 3, Bone::Head, head)      // muzzle
                  .box({-0.02f, 0.32f, -0.455f}, {0.02f, 0.345f, -0.45f}, kNosePink, Bone::Head, head)
                  .eyes(0.4f, -0.425f, 0.12f, 0.055f, Bone::Head, head, rgba(70, 150, 70))
                  .slot({-0.13f, 0.48f, -0.34f}, {-0.05f, 0.57f, -0.28f}, 1, Bone::Head, head)     // ears
                  .slot({0.05f, 0.48f, -0.34f}, {0.13f, 0.57f, -0.28f}, 1, Bone::Head, head)
                  .slot({-0.03f, 0.32f, 0.22f}, {0.03f, 0.6f, 0.28f}, 2, Bone::Tail, {0.0f, 0.34f, 0.22f}) // tail up
                  .legs(0.07f, -0.15f, 0.15f, 0.18f, 0.035f, 0, 3)
                  .build();
    a.model.palettes = {{rgba(240, 160, 80), rgba(206, 116, 50), rgba(252, 236, 214)},   // ginger tabby
                        {rgba(150, 150, 160), rgba(100, 100, 112), rgba(240, 240, 240)}, // grey
                        {rgba(56, 52, 60), rgba(40, 36, 44), rgba(246, 246, 246)},       // tuxedo
                        {rgba(250, 248, 242), rgba(236, 226, 210), rgba(250, 248, 242)}}; // white
    Husbandry& h = a.husbandry;
    h.tameItems = {"raw_fish", "cooked_fish"};
    h.tameChance = 0.34f;
    h.breedItems = {"raw_fish", "cooked_fish"};
    return a;
}

void addHusbandry(ArchetypeDesc& a) {
    Husbandry& h = a.husbandry;
    if (a.name == "rabbit") {
        h.breedItems = {"carrot", "flower_gold"};
        h.growSeconds = 900.0f;
    } else if (a.name == "fawn") {
        h.breedItems = {"wheat", "apple"};
    } else if (a.name == "chicken") {
        h.breedItems = {"wheat_seeds"};
        h.layItem = "egg";
    } else if (a.name == "duck") {
        h.breedItems = {"wheat_seeds"};
        h.layItem = "egg";
        h.layMinSeconds = 400.0f;
        h.layMaxSeconds = 800.0f;
    }
}

ArchetypeDesc withHusbandry(ArchetypeDesc a) {
    addHusbandry(a);
    return a;
}

} // namespace

void registerDefaultCreatures(Catalog& c) {
    // Order is the wire id: append only.
    c.add(withHusbandry(rabbit()));
    c.add(withHusbandry(fawn()));
    c.add(withHusbandry(duck()));
    c.add(hedgehog());
    c.add(frog());
    c.add(crab());
    c.add(minnow());
    c.add(reefFish());
    c.add(pufferfish());
    c.add(jellyfish());
    c.add(anglerfish());
    c.add(bat());
    c.add(caveNewt());
    c.add(emberEel());
    c.add(villager());
    c.add(ashImp());
    c.add(withHusbandry(chicken())); // appended: wire ids are append-only
    c.add(gloomling());
    c.add(boneKnight());
    c.add(shade());        // night monsters (day/night thread)
    c.add(brambleHound());
    c.add(sheep()); // husbandry (workstream J)
    c.add(cow());
    c.add(fox());
    c.add(cat());
    c.add(mossGuardian()); // town guardian (trading thread)
    c.add(cinderKnight()); // hell fortresses (workstream M, Phase 4)
    c.add(hollowKing());   // the final boss
    c.add(trout());        // more fish (shipwrecks thread)
    c.add(salmon());
    c.add(angelfish());
    c.add(seahorse());
    c.add(mantaRay());
    c.add(lanternfish());
    c.add(catfish());
}

const Model& playerModel() {
    static const Model m = [] {
        Model p = humanoid(1, 2, 3, 1.04f);
        p.palettes = {{rgba(236, 196, 164), rgba(70, 150, 140), rgba(60, 70, 100)}};
        p.parts.push_back({{-0.27f, 1.62f, -0.27f}, {0.27f, 1.76f, 0.27f}, {0.0f, 1.2f, 0.0f}, rgba(60, 40, 30),
                           Bone::Head, 0, 0.0f});
        return p;
    }();
    return m;
}

} // namespace dc::creatures
