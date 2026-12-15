#pragma once
// Private pieces of the creature system shared by system.cpp, brain.cpp,
// locomotion.cpp and spawning.cpp.

#include <deque>
#include <unordered_map>
#include <vector>

#include <entt/entity/registry.hpp>

#include "dc/creatures/pathfinding.hpp"
#include "dc/creatures/steering.hpp"
#include "dc/creatures/system.hpp"

namespace dc::creatures::detail {

// ---- Small deterministic RNG (per creature and per system) ------------------

struct Rng {
    u64 state = 0x9E3779B97F4A7C15ull;
    u64 next();
    f32 uniform();                 // [0, 1)
    f32 range(f32 lo, f32 hi);     // [lo, hi)
    i32 rangeInt(i32 lo, i32 hi);  // [lo, hi]
};

// ---- Components ------------------------------------------------------------

struct Identity {
    net::EntityId id = net::kInvalidEntity;
    ArchetypeId archetype = kNoArchetype;
    u8 variant = 0;
    SpawnCategory category = SpawnCategory::None;
};

struct Motion {
    vec3 pos{0.0f};
    vec3 vel{0.0f};
    f32 yaw = 0.0f;
    f32 pitch = 0.0f;
    bool onGround = false;
    bool blocked = false;    // hit a wall last step
    Medium medium = Medium::Air; // medium at the body centre
    Medium feetMedium = Medium::Air;
};

struct Vitals {
    u16 health = 1;
    u16 maxHealth = 1;
    f32 hazardTimer = 0.0f;  // seconds until the next lava/suffocation hit
    f32 outOfMedium = 0.0f;  // seconds spent outside the breathable medium
    u16 deadTicks = 0;       // > 0: dying, despawn when it reaches the limit
    f32 attackCooldown = 0.0f;
    f32 panic = 0.0f;        // seconds of fleeing left after being hurt (hostiles: chasing the attacker)
    vec3 panicFrom{0.0f};
    f32 stagger = 0.0f;      // seconds of knockback left: no steering, the body just flies and slides
    net::PlayerId lastAttacker = net::kInvalidPlayer;
};

struct Brain {
    Behaviour behaviour = Behaviour::Idle;
    net::Tick nextThink = 0;
    f32 behaviourTime = 0.0f; // seconds left before the behaviour may end on its own
    vec3 goal{0.0f};
    bool hasGoal = false;
    bool running = false;
    vec3 lookAt{0.0f};
    bool hasLookAt = false;
    net::PlayerId target = net::kInvalidPlayer;
    net::EntityId prey = net::kInvalidEntity; // guardians: the monster being hunted
    Anim anim = Anim::Idle;
    Rng rng;
};

struct Nav {
    std::vector<ivec3> path;
    u32 next = 0;
    ivec3 goalCell{0};
    bool pending = false;  // queued for the pathfinder
    vec3 progressPos{0.0f};
    f32 progressTimer = 0.0f;
};

struct Home {
    vec3 pos{0.0f};
    ivec3 settlement{0};
    f32 radius = 24.0f;
    // Shopkeepers: the spot behind their shop's counter, and the customer's
    // side of it (they face that way while they work).
    bool hasWork = false;
    vec3 work{0.0f};
    vec3 counter{0.0f};
};

struct Frozen {}; // tag: no player in range this tick

// Husbandry state (every creature has one; most never use it).
struct Life {
    f32 age = 1.0e9f;          // seconds since birth (large = grown)
    u64 owner = 0;             // tamed: the owner's Observer::ownerKey
    bool sitting = false;
    bool persistent = false;   // never despawns; saved (tamed, bred or fed)
    f32 love = 0.0f;           // seconds left looking for a mate
    f32 breedCooldown = 0.0f;
    f32 sheared = 0.0f;        // > 0: sheared this many seconds ago
    f32 layTimer = 0.0f;       // seconds to the next egg (0 = not started)
    net::EntityId guardTarget = net::kInvalidEntity;
    f32 guardTime = 0.0f;
};

// What a creature's husbandry wants this think (filled in by the system).
struct Cues {
    bool sitting = false;
    bool hasFollow = false;
    vec3 follow{0.0f};
    f32 followNear = 2.0f;   // Follow scores only when farther than this
    f32 followScore = 0.0f;
    bool hasMate = false;
    vec3 mate{0.0f};
    bool hasGuard = false;
    vec3 guard{0.0f};
};

// ---- Shared state ----------------------------------------------------------

struct SettlementRecord {
    Settlement data;
    std::vector<net::EntityId> villagers;
};

struct IVec3Hash {
    usize operator()(ivec3 v) const;
};

struct Env {
    const world::World& world;
    const MediumTable& media;
    bool walkable(ivec3 cell, const WalkerShape& shape) const { return isStandable(world, media, cell, shape); }
    Medium at(ivec3 v) const { return media.at(world, v); }
    Medium at(vec3 p) const { return media.at(world, ivec3(glm::floor(p))); }
};

WalkerShape shapeOf(const ArchetypeDesc& a);
bool isSwimmerLike(const ArchetypeDesc& a); // swimmer or flier: free 3D steering
Medium homeMedium(const ArchetypeDesc& a);  // the medium it lives in

// locomotion.cpp: advances one creature by dt.
void moveCreature(const Env& w, const ArchetypeDesc& a, Motion& m, Brain& b, Nav& nav,
                  std::span<const Neighbour> flockmates, f32 dt);
// Moves an axis-aligned box through solid voxels, one axis at a time.
void moveBox(const Env& w, vec3& pos, vec3& vel, f32 halfWidth, f32 height, vec3 delta, bool& onGround,
             bool& blocked);
bool boxFree(const Env& w, vec3 pos, f32 halfWidth, f32 height);

// bodies.cpp: creature-creature and creature-player collision. Bodies are
// upright cylinders (feet at pos); mass 0 means immovable (players).
struct Body {
    vec3 pos{0.0f};
    f32 radius = 0.3f;
    f32 height = 1.0f;
    f32 mass = 1.0f;
    vec2 heading{0.0f}; // unit horizontal walking direction, or zero when still
};
struct BodyScratch {
    std::vector<std::pair<u64, u32>> grid; // (cell key, body index), sorted
};
// Horizontal displacements (one per body) that push overlapping bodies apart.
void resolveOverlaps(std::span<const Body> bodies, std::vector<vec2>& push, BodyScratch& scratch);

// brain.cpp: utility scoring and behaviour setup.
struct ThinkContext {
    const Env& w;
    const ArchetypeDesc& a;
    std::span<const Observer> players;
    std::span<const Neighbour> neighbours; // nearby creatures (any kind), for socializing
    const SettlementRecord* settlement;    // villagers only
    const Home* home;
    f32 dt;
    const Cues* cues = nullptr;
    f32 daylight = 1.0f;                   // CreatureEnv::daylight this tick
    // Guardians: the nearest live monster inside their settlement, if any.
    net::EntityId prey = net::kInvalidEntity;
    vec3 preyPos{0.0f};
};
// Villagers go to bed when daylight drops below this and get up above it.
inline constexpr f32 kBedtimeDaylight = 0.25f;
// Shopkeepers mind their shop while daylight is above this.
inline constexpr f32 kWorkDaylight = 0.5f;
// Re-scores behaviours; returns true if the goal changed (needs a new path).
bool think(const ThinkContext& ctx, Motion& m, Brain& b, Vitals& v);
f32 scoreOf(const ThinkContext& ctx, const Motion& m, const Brain& b, const Vitals& v, Behaviour behaviour);

// spawning.cpp: finds a spawn spot for one category near a player.
struct SpawnSpot {
    vec3 pos{0.0f};
    ArchetypeId archetype = kNoArchetype;
    u8 group = 1;
};
// daylight: 0 (night) .. 1 (day), for SpawnRule::maxLight and nightOnly.
std::optional<SpawnSpot> findSpawn(const Env& w, const worldgen::Generator* gen, const Catalog& catalog,
                                   SpawnCategory category, vec3 around, f32 minDist, f32 maxDist, Rng& rng,
                                   f32 daylight = 1.0f);
// Nothing solid in the kSkyCheck cells above `cell` (open to the sky).
bool openSky(const Env& w, ivec3 cell);
// Light a spawn at `cell` would see (0..15): the brighter of sky light (open
// sky at this daylight; covered = 0) and block light from emitters within 8
// blocks (emission minus Manhattan distance; walls are ignored, so it errs
// towards bright).
u32 spawnLight(const Env& w, ivec3 cell, f32 daylight);
// A night is when daylight is below this (SpawnRule::nightOnly).
inline constexpr f32 kNightDaylight = 0.25f;
// A nearby free spot of the same kind as `origin` for group members.
std::optional<vec3> groupSpot(const Env& w, const ArchetypeDesc& a, vec3 origin, Rng& rng);

} // namespace dc::creatures::detail
