#pragma once
// Creature archetypes: everything that differs between a rabbit, a reef fish
// and a villager is data here, so new creatures (including hostile monsters in
// hell) are a new ArchetypeDesc, not new code. Server and client must build
// the same catalog in the same order: EntityState::archetype is an index into it.

#include <array>
#include <climits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/creatures/medium.hpp"
#include "dc/creatures/model.hpp"
#include "dc/net/protocol.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::creatures {

using ArchetypeId = u16;
inline constexpr ArchetypeId kNoArchetype = 0; // players and anything without a catalog entry

// How a creature moves. Walkers follow voxel paths (A*); hoppers are walkers
// that move in jumps; swimmers and fliers steer freely in 3D inside their medium.
enum class Locomotion : u8 { Walker, Hopper, Swimmer, Flier };

// How it reacts to players.
enum class Temperament : u8 {
    Docile,   // ignores players
    Skittish, // runs (or hides) when a player comes close
    Hostile,  // hunts players in senseRadius and attacks in reach
    Villager, // lives in a settlement, greets players, trades, sleeps at home at night
    Guardian, // keeps a settlement: hunts monsters inside it, never harms players or villagers
};

// Spawn pools. Each player's neighbourhood has a cap per category (CreatureConfig).
enum class SpawnCategory : u8 { None = 0, Ground, Water, Cave, Lava, Settlement, Monster, Count };

// What daylight does to a creature: nothing, sets it burning while it stands
// under open sky (it takes Fire damage), or makes it fade away (despawn) a few
// at a time once no player is close.
enum class DaylightReaction : u8 { None = 0, Burn, Fade };

// Utility AI behaviours. Each tick a creature thinks, every behaviour its
// archetype allows is scored and the best one runs (see brain.cpp).
enum class Behaviour : u8 {
    Idle = 0,  // stand, look around
    Wander,    // walk/swim/fly to a random reachable spot nearby
    Graze,     // stop and nibble (cosmetic idle with its own animation)
    Flee,      // run from the nearest threat
    Hide,      // curl up or puff up in place while a threat is near
    Roost,     // bats: hang from a ceiling
    Visit,     // villagers: walk to a point of interest in the settlement
    Socialize, // villagers: walk up to another villager or a player and chat
    GoHome,    // back inside the home radius
    Hunt,      // hostile: chase a player; guardians: chase a monster in the settlement
    Attack,    // hostile: hit a player in reach; guardians: hit the monster
    Escape,    // get out of a bad medium (land animal in water, fish on land)
    // Husbandry (appended): any archetype with Husbandry data gets these.
    Follow,    // pets: keep near the owner; babies: near a grown one; others: a player holding their food
    Mate,      // in love: walk to a partner in love and make a baby
    Sit,       // pets told to stay
    Guard,     // guarding pets: go for what attacks the owner, or what the owner attacks
    Sleep,     // villagers at night: walk to their bed (or home) and lie there until morning
    Work,      // villagers with a shop, by day: stand behind its counter (trading)
    Count
};

using BehaviourWeights = std::array<f32, static_cast<usize>(Behaviour::Count)>;

constexpr BehaviourWeights weights(std::initializer_list<std::pair<Behaviour, f32>> list) {
    BehaviourWeights w{};
    for (const auto& [b, v] : list)
        w[static_cast<usize>(b)] = v;
    return w;
}

struct SpawnRule {
    SpawnCategory category = SpawnCategory::Ground;
    std::vector<worldgen::Stratum> strata;  // empty = any
    std::vector<std::string> groundBlocks;  // block under the feet (walkers) or the sea floor (swimmers); empty = any
    std::vector<std::string> nearBlocks;    // one of these within 4 m (coral for reef fish); empty = none needed
    std::vector<worldgen::Biome> biomes;    // surface biome of the spawn column; empty = any
    i32 minY = INT_MIN;
    i32 maxY = INT_MAX;
    i32 minDepth = 0;       // swimmers: fluid cells above the spawn point plus below, at least this many
    bool needsSky = false;  // open sky above (surface animals)
    bool needsCover = false; // a roof above (cave creatures)
    // Light (dc/world/day_cycle.hpp): spawns only where the brighter of block
    // light (torches, lava) and sky light at the current daylight is at most
    // this. 15 = anywhere. Monsters use 7, so torches and daylight keep them away.
    u8 maxLight = 15;
    bool nightOnly = false;  // only while it is night (daylight below 0.25), even in shade
    u8 groupMin = 1;
    u8 groupMax = 1;
    f32 weight = 1.0f;
};

// Animal husbandry (workstream J). Item names resolve against the shared
// content file in the sim; the creatures module never sees items. An
// archetype with no lists set does none of this.
struct Husbandry {
    // Breeding: one of these fed to a grown animal that has rested since its
    // last baby puts it in love; two in love within 8 m meet and make a baby,
    // which grows up in growSeconds (each feed takes a tenth off). A player
    // holding one is followed. Empty = never breeds.
    std::vector<std::string> breedItems;
    f32 growSeconds = 1200.0f;
    f32 breedCooldownSeconds = 300.0f;
    // Taming: each feed of one of these tames a wild one with tameChance. A
    // tamed animal follows its owner (teleporting along when left far
    // behind), sits or stands when the owner uses an empty hand on it, and
    // heals on breed food. Empty = never tamed.
    std::vector<std::string> tameItems;
    f32 tameChance = 0.33f;
    bool guards = false; // tamed: attacks what hurts its owner and what its owner hits
    // Shearing: shears take the fleece (ModelPart::fleece) of a grown one and
    // drop 1..3 of shearItems[variant] (or [0]); it grows back after regrowSeconds.
    std::vector<std::string> shearItems;
    f32 regrowSeconds = 90.0f;
    // Milking: `milkFrom` used on a grown one becomes `milkInto` (an empty bucket into milk).
    std::string milkFrom;
    std::string milkInto;
    // Laying: a grown one drops one `layItem` every layMinSeconds..layMaxSeconds.
    std::string layItem;
    f32 layMinSeconds = 300.0f;
    f32 layMaxSeconds = 600.0f;
    // Dyeing: dyeItems[v] used on it makes it variant v ("" = no dye for that variant).
    std::vector<std::string> dyeItems;

    bool breeds() const { return !breedItems.empty(); }
    bool tameable() const { return !tameItems.empty(); }
};

struct ArchetypeDesc {
    std::string name;              // unique, e.g. "rabbit"
    net::EntityKind kind = net::EntityKind::Creature;
    Locomotion locomotion = Locomotion::Walker;
    Temperament temperament = Temperament::Docile;
    f32 halfWidth = 0.3f;          // collision box
    f32 height = 0.6f;
    // Radius of the upright cylinder other creatures and players bump into; 0 =
    // halfWidth. Larger than halfWidth for creatures drawn wider than their
    // world box (the townsfolk figures are ~1.2 m across, but fit 1 m doors).
    f32 bodyRadius = 0.0f;
    f32 walkSpeed = 1.5f;          // m/s
    f32 runSpeed = 3.5f;
    f32 jumpVelocity = 7.0f;
    f32 turnRate = 6.0f;           // radians per second
    u16 maxHealth = 6;
    f32 thinkHz = 4.0f;            // how often it re-scores behaviours when near a player
    f32 wanderRadius = 10.0f;
    f32 fearRadius = 6.0f;         // skittish: flee or hide when a player is this close
    f32 senseRadius = 16.0f;       // hostile: notice players this far
    f32 attackReach = 1.6f;
    u16 attackDamage = 2;
    f32 attackCooldown = 1.0f;     // seconds
    f32 attackKnockback = 4.0f;    // m/s pushed onto the player it hits
    f32 knockbackResistance = 0.0f; // 0..1: share of weapon knockback ignored (heavy monsters)
    bool schools = false;          // swimmers/fliers flock with their own kind
    bool canSwim = false;          // walkers that paddle on water instead of avoiding it
    bool fireproof = false;        // lava does not hurt
    Medium breathes = Medium::Air; // out of this medium it suffocates (fish on land)
    DaylightReaction daylight = DaylightReaction::None; // night monsters burn or fade at dawn
    BehaviourWeights behaviours{};
    std::vector<SpawnRule> spawns;
    Model model;
    Husbandry husbandry;
};

class Catalog {
public:
    Catalog(); // id 0 is reserved (kNoArchetype)

    // Returns the new id, or kNoArchetype if the name is taken.
    ArchetypeId add(ArchetypeDesc desc);
    const ArchetypeDesc& get(ArchetypeId id) const { return m_archetypes[id < m_archetypes.size() ? id : 0]; }
    std::optional<ArchetypeId> find(std::string_view name) const;
    usize size() const { return m_archetypes.size(); }
    std::span<const ArchetypeDesc> all() const { return m_archetypes; }

private:
    std::vector<ArchetypeDesc> m_archetypes;
};

// The game's creatures (roster.cpp): cute and bright on the surface, darker and
// stranger the deeper you go. Built once, shared by server and client.
const Catalog& defaultCatalog();
void registerDefaultCreatures(Catalog& catalog);

// The box model remote players are drawn with.
const Model& playerModel();

} // namespace dc::creatures
