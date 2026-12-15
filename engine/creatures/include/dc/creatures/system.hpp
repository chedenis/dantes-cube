#pragma once
// The server's creatures: spawning, AI, movement and health, stored in an EnTT
// registry. Owned by sim::Sim and ticked once per sim tick; the Sim appends
// creature EntityStates to the replicated entity list. Headless.
//
// Costs are bounded per tick: creatures think at their archetype's rate (and
// rarely when no player is near), path searches share a node budget, spawn
// attempts are capped, and creatures far from every player are frozen, then
// despawned.

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/creatures/settlement.hpp"
#include "dc/net/protocol.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::creatures {

// Melee: a player's swing. Projectile: an arrow.
enum class DamageCause : u8 { Generic = 0, Fall, Drown, Lava, Fire, Creature, Suffocate, Melee, Projectile };

inline constexpr usize kSpawnCategoryCount = static_cast<usize>(SpawnCategory::Count);

struct CreatureConfig {
    const Catalog* catalog = nullptr; // null = defaultCatalog()
    f32 activeRadius = 96.0f;    // metres; beyond every player's, creatures freeze
    f32 despawnRadius = 144.0f;  // beyond every player's, creatures despawn
    f32 spawnMinDistance = 20.0f;
    f32 spawnMaxDistance = 64.0f;
    u32 spawnAttemptsPerTick = 2;
    u32 maxCreatures = 512;
    // Creatures per category around each player (Ground, Water, Cave, Lava, Settlement, Monster).
    std::array<u16, kSpawnCategoryCount> capPerPlayer{0, 16, 16, 8, 3, 0, 8};
    u32 pathNodeBudgetPerTick = 2048; // about 1 ms per tick in the worst case (Release)
    u32 pathNodesPerSearch = 768;
    u32 maxVillagersPerSettlement = 8;
};

// A player the creatures can see.
struct Observer {
    Observer() = default;
    Observer(net::PlayerId p, net::EntityId e, vec3 feet, u64 key = 0, std::string_view heldItem = {})
        : player(p), entity(e), position(feet), ownerKey(key), held(heldItem) {}

    net::PlayerId player = net::kInvalidPlayer;
    net::EntityId entity = net::kInvalidEntity;
    vec3 position{0.0f}; // feet
    // False for creative and spectator players: hostiles never pick them as a
    // target (and drop them if they were chasing). They still keep creatures
    // near them active and count for spawning.
    bool targetable = true;
    // Stable across sessions (the Sim hashes the player's name); pets know
    // their owner by it, also while the owner is offline.
    u64 ownerKey = 0;
    // Name of the item in the player's hand ("" = none): animals follow a
    // player holding their breed food. Must outlive the tick call.
    std::string_view held;
};

struct CreatureEnv {
    const world::World* world = nullptr;
    const worldgen::Generator* generator = nullptr; // strata for spawn rules
    std::function<net::EntityId()> allocateId;      // shared with player entities
    std::function<void(net::PlayerId, u16, DamageCause)> damagePlayer; // hostile attacks
    // Knockback from a hostile hit: a velocity change (m/s) for the player.
    std::function<void(net::PlayerId, vec3)> pushPlayer;
    const SettlementSource* settlements = nullptr;
    u64 seed = 0;
    // Daylight now, 0 (night) .. 1 (day) (world::daylightAt). Null = always
    // full day. Spawn light rules and DaylightReaction read it.
    std::function<f32()> daylight;
};

struct CreatureStats {
    u32 alive = 0;
    u32 thinks = 0;          // this tick
    u32 pathSearches = 0;    // this tick
    u32 pathNodes = 0;       // this tick
    u32 pathQueue = 0;       // waiting for budget
    u32 frozen = 0;          // out of every player's active radius
    u64 spawnedTotal = 0;
    u64 despawnedTotal = 0;
    std::array<u32, kSpawnCategoryCount> perCategory{};
};

// A blow against a creature: from a player's weapon, an arrow, or the world.
struct Hit {
    u16 amount = 0;
    DamageCause cause = DamageCause::Generic;
    vec3 from{0.0f};          // where the blow came from (knockback points away from it)
    f32 knockback = 0.0f;     // m/s, scaled down by the archetype's knockbackResistance
    net::PlayerId attacker = net::kInvalidPlayer; // hostiles turn on the attacker; drops need one
};

// Something a weapon can hit: a live creature's world box.
struct Target {
    net::EntityId id = net::kInvalidEntity;
    net::EntityKind kind = net::EntityKind::Creature;
    ArchetypeId archetype = kNoArchetype;
    vec3 min{0.0f};
    vec3 max{0.0f};
};

// A creature that died this tick (hits, lava, suffocation).
struct Death {
    net::EntityId id = net::kInvalidEntity;
    ArchetypeId archetype = kNoArchetype;
    vec3 position{0.0f};      // feet
    DamageCause cause = DamageCause::Generic;
    net::PlayerId killer = net::kInvalidPlayer; // the player whose hit killed it, if any
};

// Debug view of one creature.
struct CreatureInfo {
    net::EntityState state; // growth and creatureFlags filled in; owner only when the owner is observed
    Behaviour behaviour = Behaviour::Idle;
    SpawnCategory category = SpawnCategory::None;
    vec3 goal{0.0f};
    bool hasPath = false;
    // Settlement creatures (villagers, guardians, plaza chickens): their home
    // (a villager's front door) and the settlement centre it belongs to.
    bool hasHome = false;
    vec3 home{0.0f};
    ivec3 settlement{0};
    // Shopkeepers: where they stand behind their shop's counter by day (the
    // shop's workstation, next to it, sets their trade).
    bool hasWork = false;
    vec3 work{0.0f};
    u64 ownerKey = 0;        // 0 = wild
    f32 ageSeconds = 0.0f;   // since birth; grown once it reaches Husbandry::growSeconds
    bool persistent = false; // kept and saved (tamed, bred or fed by a player)
};

// ---- Husbandry ---------------------------------------------------------------

enum class FeedResult : u8 {
    Refused = 0, // not food for it, or it is not ready (keep the item)
    InLove,      // grown and rested: looking for a mate
    Grew,        // a baby grew a little
    Tamed,       // now the feeder's pet
    TameFailed,  // ate it, still wild (try again)
    Healed,      // a hurt pet ate breed food
};

// Something an animal laid (an egg) since the last drainLaid().
struct Laid {
    ArchetypeId archetype = kNoArchetype; // Husbandry::layItem says what
    vec3 position{0.0f};
};

// A creature worth keeping: tamed, bred, or fed by a player. Such creatures
// never despawn; when their chunk unloads they wait (still saved) until it
// loads again. The Sim writes them with the world.
struct SavedCreature {
    std::string archetype;     // by name, so a save survives roster changes
    u8 variant = 0;
    vec3 position{0.0f};
    f32 yaw = 0.0f;
    u16 health = 0;
    f32 ageSeconds = 1.0e9f;   // since birth (large = grown)
    u64 ownerKey = 0;
    bool sitting = false;
    f32 shearedSeconds = 0.0f; // > 0: sheared, grows back when it reaches regrowSeconds
    f32 breedCooldown = 0.0f;  // seconds before it can fall in love again
    f32 layTimer = 0.0f;       // seconds until the next egg (0 = pick a new time)
};

class CreatureSystem : NonCopyable {
public:
    CreatureSystem(CreatureEnv env, const CreatureConfig& config);
    ~CreatureSystem();

    void tick(net::Tick tick, f32 dt, std::span<const Observer> players);

    // Every live creature, for replication.
    void appendStates(std::vector<net::EntityState>& out) const;
    // Creatures removed since the last call.
    void drainDespawned(std::vector<net::EntityId>& out);

    // Spawns one creature regardless of spawn rules (tests, debug, quests).
    net::EntityId spawn(ArchetypeId archetype, vec3 position, u8 variant = 0);
    // Returns false if the creature does not exist. At 0 health it dies.
    bool damage(net::EntityId id, u16 amount, DamageCause cause);
    // Damage with knockback and an attacker. Returns false if the creature
    // does not exist or is already dying. A hit creature flinches (no
    // steering for a moment), skittish ones flee, hostile ones turn on the attacker.
    bool hit(net::EntityId id, const Hit& hit);
    // Live (not dying) creatures whose box comes within `radius` of `centre`.
    void query(vec3 centre, f32 radius, std::vector<Target>& out) const;
    // Creatures that died since the last call (for loot and kill counts).
    void drainDeaths(std::vector<Death>& out);
    void despawn(net::EntityId id);
    void clear();
    // Natural spawning caps per category around each player, starting from
    // CreatureConfig::capPerPlayer. The sim lowers them for difficulty and
    // game rules (Peaceful: no monsters; doMobSpawning off: none at all).
    void setSpawnCaps(const std::array<u16, kSpawnCategoryCount>& capPerPlayer);
    const std::array<u16, kSpawnCategoryCount>& spawnCaps() const;

    // ---- Husbandry (see Husbandry in catalog.hpp) ----
    // Feeds `item` (an item name) to a creature from `feeder`. Breed food puts
    // a grown, rested animal in love and makes a baby grow; tame food may tame
    // a wild one to feeder.ownerKey; a hurt pet heals on breed food.
    FeedResult feed(net::EntityId id, std::string_view item, const Observer& feeder);
    // The owner sits a standing pet or stands a sitting one. Returns whether
    // it now sits, or nullopt when it is not ownerKey's pet.
    std::optional<bool> toggleSitting(net::EntityId id, u64 ownerKey);
    // Shears a grown animal that has its fleece. Returns its variant (the
    // colour of what falls off) or nullopt (bare, a baby, or no fleece).
    std::optional<u8> shear(net::EntityId id);
    // A grown animal that gives milk into `container` (an item name).
    bool milkable(net::EntityId id, std::string_view container) const;
    // Dyes a creature: `dye` (an item name) picks the variant from its
    // Husbandry::dyeItems. False when it is not dyeable with it or already that colour.
    bool dye(net::EntityId id, std::string_view dye);
    // Eggs laid since the last call.
    void drainLaid(std::vector<Laid>& out);
    // Every persistent creature, live or waiting for its chunk.
    void savePersistent(std::vector<SavedCreature>& out) const;
    // Brings saved creatures back (each appears once its chunk is loaded).
    // Unknown archetype names are skipped.
    void restore(std::span<const SavedCreature> saved);

    std::optional<CreatureInfo> info(net::EntityId id) const;
    usize count() const;
    const CreatureStats& stats() const;
    const Catalog& catalog() const;
    const MediumTable& media() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dc::creatures
