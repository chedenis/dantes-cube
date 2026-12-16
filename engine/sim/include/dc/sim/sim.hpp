#pragma once
// The authoritative simulation (frozen interface). Runs at a fixed 30 Hz.
// Owns the world, players and entities; validates every edit. Has no
// graphics or window code, so it runs headless as a dedicated server.

#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/creatures/settlement.hpp"
#include "dc/creatures/system.hpp"
#include "dc/items/brewing.hpp"
#include "dc/items/campfire.hpp"
#include "dc/items/content.hpp"
#include "dc/items/enchant.hpp"
#include "dc/items/effects.hpp"
#include "dc/items/furnace.hpp"
#include "dc/items/hunger.hpp"
#include "dc/items/inventory.hpp"
#include "dc/items/progress.hpp"
#include "dc/items/trading.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/boss.hpp"
#include "dc/sim/commands.hpp"
#include "dc/sim/growth.hpp"
#include "dc/sim/structures.hpp"
#include "dc/world/rules.hpp"
#include "dc/world/map.hpp"
#include "dc/world/signs.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::sim {

struct SimConfig {
    worldgen::Seed seed{0xDA17E5C0BEull};
    worldgen::GeneratorParams generator;  // terrain shape (tests use a flat, cave-free world)
    u32 tickRateHz = 30;
    i32 viewRadiusChunks = 8;           // horizontal and vertical chunk radius kept loaded per player
    f32 maxReach = 6.0f;                // metres; edits beyond this are rejected
    std::filesystem::path saveDir;      // empty = no saving
    u32 fluidUpdatesPerTick = 4096;     // flow-sim cell updates per tick; the rest wait for the next tick
    // Background threads that load chunks from the save and generate new ones,
    // so a tick never waits on terrain. Finished chunks join the world on a
    // later tick (players treat chunks not loaded yet as solid). 0 = load and
    // generate on the sim thread inside tick(): the world after each tick is
    // exactly reproducible (tests, tools). The game client and the dedicated
    // server use a few.
    u32 chunkWorkerThreads = 0;
    // Creatures: animals, fish and villagers spawn and think on the server.
    bool spawnCreatures = true;
    creatures::CreatureConfig creatures;
    // Where villagers live (towns). Null = no villagers.
    std::shared_ptr<const creatures::SettlementSource> settlements;
    // Extra generation passes (towns, trees, quest sites), added to the Sim's
    // Generator in this order right after it is built. Each must be pure (see
    // worldgen::FeaturePass) so every server and client agrees on the world.
    std::vector<std::shared_ptr<const worldgen::FeaturePass>> featurePasses;
    // Text for signs that generation passes place (town name boards): called
    // on the sim thread with the Sim's generator (its seed may come from the
    // save) when a chunk is generated (not when it is loaded from the save),
    // appending the signs inside that chunk. Text a player already wrote there
    // wins; entries on voxels that are not signs are ignored.
    std::function<void(const worldgen::Generator&, world::ChunkCoord, std::vector<world::SignText>&)> generatedSigns;
    // Loot chests that generation passes place (dungeons, mineshafts, ruins;
    // dc/sim/structures.hpp). Called like generatedSigns when a chunk is
    // generated; each chest listed is filled from its loot table once per world
    // (the Sim remembers it, so a chest emptied by a player stays empty when an
    // unedited chunk is generated again). Needs content; entries on voxels that
    // are not chests or barrels are ignored.
    GeneratedChestSource generatedChests;
    // Monster spawner blocks and what they spawn (dc/sim/structures.hpp).
    std::vector<SpawnerRule> spawners;
    SpawnerParams spawner;
    // The final boss (dc/sim/boss.hpp): its lair (set by the pass that carves
    // it; empty = no boss) and how it fights.
    std::optional<BossLair> bossLair;
    BossParams boss;
    // Items, drops and recipes. Null = no inventories: any block may be placed
    // freely (tools and tests). Set = survival rules: breaking gives the drop,
    // placing spends the selected hotbar item, crafting needs inputs and station.
    std::shared_ptr<const items::Content> content;
    // Blocks that grow over time (saplings into trees; dc/sim/growth.hpp).
    // Null = nothing grows.
    std::shared_ptr<const GrowthRules> growth;
    // Survival: a Break is accepted only after the player held attack
    // (PlayerCommand::attack) for most of items::breakSeconds() since the
    // last break. Off = breaks are instant (tests that script edits).
    bool checkBreakTime = true;
    f32 stationReach = 4.0f;            // metres from the eye to a crafting station block
    // Furnaces: seconds per smelt (fuel values count smelts). A furnace keeps
    // burning while its chunk is unloaded; players open one within maxReach.
    f32 smeltSeconds = 10.0f;
    // Trading (dc/items/trading.hpp): a villager restocks its sold-out offers
    // this long after its last restock. Players trade within maxReach.
    f32 tradeRestockSeconds = 600.0f;
    // Campfires cook one raw food per spot in this many seconds, with no fuel.
    f32 campfireCookSeconds = 30.0f;
    // Brewing stands (dc/items/brewing.hpp): seconds per brew.
    f32 brewSeconds = 20.0f;
    // Splash potions: thrown like arrows (gravity arrowGravity, this speed),
    // they break on the first block or entity and reach every player and
    // creature within splashRadius metres (full strength at the centre).
    f32 splashThrowSpeed = 12.0f;
    f32 splashRadius = 4.0f;
    // Hunger (dc/items/hunger.hpp): survival only (needs content). Off = the
    // food bar stays full and players never heal from food.
    bool hunger = true;
    items::HungerRules hungerRules;
    // Dropped items (a break with a full inventory, or InventoryOp::Drop) lie
    // in the world as EntityKind::Item until a player walks over them.
    f32 itemPickupRadius = 1.5f;        // metres from the player's feet-to-eye segment
    f32 itemLifetimeSeconds = 300.0f;   // then they despawn
    f32 dropPickupDelaySeconds = 1.5f;  // before anyone can pick up an item thrown on purpose
    // Combat. Players hit monsters and animals, never villagers; pvp lets them hit each other.
    bool pvp = false;
    f32 arrowGravity = 12.0f;           // m/s^2
    f32 arrowStuckSeconds = 20.0f;      // an arrow in a block stays this long
    f32 hurtImmunitySeconds = 0.5f;     // after a creature hits a player, other creature hits are ignored
    // Day and night (dc/world/day_cycle.hpp): a day lasts dayLengthSeconds,
    // half daylight and half night. 0 = no cycle (always the fixed afternoon).
    // Night monsters spawn in the dark and burn or fade at dawn.
    f32 dayLengthSeconds = 1200.0f;
    f32 startTimeOfDay = 0.02f;         // new worlds start just after sunrise
    // Maps (dc/world/map.hpp): players carrying the content's map item survey
    // the columns within mapRadius metres, a full sweep every mapSweepSeconds.
    f32 mapRadius = 64.0f;
    f32 mapSweepSeconds = 2.0f;
    // Difficulty, game rules and cheats (dc/world/rules.hpp, dc/sim/commands.hpp):
    // the starting values for a new world. A saved world keeps its own
    // (rules.dcr in saveDir), changed in play by /difficulty and /gamerule.
    // rules.pvp starts as true when `pvp` above is set.
    world::Difficulty difficulty = world::Difficulty::Normal;
    world::GameRules rules;
    bool cheats = false;                // players may run cheat commands (/give, /tp, /gamerule ...)
    // Experience (dc/items/enchant.hpp). Orbs drift towards players within
    // xpAttractRadius and are collected within itemPickupRadius.
    f32 xpAttractRadius = 7.0f;         // metres
    f32 xpOrbLifetimeSeconds = 300.0f;
    // Game modes, statistics and advancements (workstream Q2, dc/items/progress.hpp).
    // gameMode: what a player new to this world starts in (a returning
    // player keeps their own, saved in progress.dcp). Hardcore: the
    // difficulty is locked to Hard and a player who dies becomes a spectator
    // where they fell; saved with the world (rules.dcr), so a hardcore world stays one.
    world::GameMode gameMode = world::GameMode::Survival;
    bool hardcore = false;
    // Advancements players can earn. Null = none (statistics still count).
    std::shared_ptr<const items::AdvancementBook> advancements;
};

struct TickResult {
    net::Tick tick = 0;
    std::vector<net::BlockEdit> edits;        // accepted this tick, in order
    std::vector<net::EntityState> entities;   // every live entity
    std::vector<net::EntityId> despawned;
    std::vector<net::CommandAck> acks;        // one per player that sent commands
    u32 fluidUpdates = 0;                     // flow-sim cells stepped this tick (edits are in `edits`)
    u32 fluidPending = 0;                     // cells still scheduled
    std::vector<net::InventorySnapshot> inventories; // players whose inventory changed (or joined)
    std::vector<net::ContainerSnapshot> containers;  // players whose open container changed (kind None: closed)
    std::vector<world::SignText> signs;       // sign text changed this tick (empty lines = removed)
    std::vector<net::ChatMessage> chat;       // chat and command replies this tick, in order
    std::vector<net::EffectsSnapshot> effects; // players whose effects changed (or joined)
    // Players whose advancements changed (or who joined), and statistics asked
    // for with PlayerCommand::wantStats; one entry per player at most.
    std::vector<net::ProgressSnapshot> progress;
};

inline constexpr u16 kMaxBreathTicks = 300; // 10 s at 30 Hz

struct PlayerInfo {
    net::PlayerId id = net::kInvalidPlayer;
    net::EntityId entity = net::kInvalidEntity;
    std::string name;
    world::MoveState move;
    f32 pitch = 0.0f;
    u32 lastSequence = 0;
    // Ticks of air left while the eyes are under water (refills in air); at 0
    // the player drowns a little every second.
    u16 breath = kMaxBreathTicks;
    u16 health = 20;
    u16 maxHealth = 20;
    u32 deaths = 0;
    u32 kills = 0;                // creatures this player finished off
    // Combat timers (seconds): until the next melee swing, how long the bow
    // has been drawn (0 = not drawing), and hurt immunity left.
    f32 attackCooldown = 0.0f;
    f32 drawSeconds = 0.0f;
    f32 immuneSeconds = 0.0f;
    // Food bar, saturation and exhaustion; eatSeconds is how long the held
    // food (or drink) has been eaten (0 = not eating).
    items::HungerState hunger;
    f32 eatSeconds = 0.0f;
    // Experience points (items::xpLevelOf gives the level) and the seed that
    // fixes enchanting table offers until this player enchants something.
    u32 xp = 0;
    u32 enchantSeed = 0;
    f32 xpCarry = 0.0f;           // fractional smelting XP not given yet
    // Status effects (dc/items/effects.hpp); kept through saves, cleared on death.
    items::EffectState effects;
    // Shield: seconds it has been held up (0 = lowered; it blocks once past
    // ShieldStats::raiseSeconds) and seconds an axe hit keeps it down.
    f32 shieldUpSeconds = 0.0f;
    f32 shieldDisabledSeconds = 0.0f;
    items::Inventory inventory;   // empty unless SimConfig::content is set
    u8 selectedSlot = 0;          // hotbar slot from the latest command
    // The container (furnace, chest) or station (enchanting table, anvil,
    // grindstone, smithing table) this player has open, if any. Station
    // inputs live with the player while it is open and go back to the
    // inventory (or the ground) when it closes, like Minecraft.
    bool containerOpen = false;
    ivec3 container{0};
    std::array<items::ItemStack, 3> station{}; // open station's slots (items::kStationSlots)
    // Spawn point: the bed this player last slept in (saved with the player).
    // A player who dies respawns beside it while it is still a bed, else at
    // the world spawn (and the bed is forgotten).
    bool hasBed = false;
    ivec3 bed{0};
    // Lying in a bed: set by using one, cleared by moving or jumping. The day
    // clock (workstream G) skips the night when every player is asleep.
    bool sleeping = false;
    // Game mode, statistics and earned advancements (names, in the order
    // earned); saved by name like the inventory.
    world::GameMode mode = world::GameMode::Survival;
    items::PlayerStats stats;
    std::vector<std::string> advancements;
};

class Sim : NonCopyable {
public:
    Sim(const world::BlockRegistry& registry, const SimConfig& config);
    ~Sim();

    net::PlayerId addPlayer(std::string_view name);
    void removePlayer(net::PlayerId player);
    const PlayerInfo* player(net::PlayerId id) const;
    std::span<const PlayerInfo> players() const;

    // Applies commands (any order, any players; stale sequences are ignored),
    // advances one fixed step, and streams chunks in and out around players.
    TickResult tick(std::span<const net::PlayerCommand> commands);

    // Puts items into a player's inventory (starting kits, quest rewards, admin
    // commands). Returns how many did not fit. Needs SimConfig::content.
    u32 give(net::PlayerId player, items::ItemStack stack);

    // Experience: adds points straight to a player (commands, tests) or drops
    // orbs worth `points` at `position` that drift to nearby players. A
    // player's worn or held gear with Mend takes the points as repairs first.
    void giveXp(net::PlayerId player, u32 points);
    void dropXp(vec3 position, u32 points);
    struct XpOrb {
        net::EntityId entity = net::kInvalidEntity;
        vec3 position{0.0f};
        u16 points = 0;
    };
    std::vector<XpOrb> xpOrbs() const;

    // The furnace at `voxel`, or null (no furnace block there, or never used).
    const items::FurnaceState* furnace(ivec3 voxel) const;
    // The trades of villager `entity`, or null (not a villager, or nobody
    // has traded with it yet). Kept while the villager lives.
    const items::TraderState* trader(net::EntityId entity) const;
    // The campfire at `voxel`, or null (no campfire there, or nothing ever cooked on it).
    const items::CampfireState* campfire(ivec3 voxel) const;
    // The brewing stand at `voxel`, or null (none there, or never used).
    const items::BrewingState* brewingStand(ivec3 voxel) const;
    // Text of every sign in the world (loaded with the save, kept while the
    // chunk is unloaded). Breaking a sign removes its text.
    const world::SignStore& signs() const;
    // The world map: every column a map carrier has surveyed (saved to map.dcm).
    const world::MapStore& map() const;
    // Where this player respawns and their compass points (bed or world spawn).
    net::PlayerHome home(net::PlayerId player) const;

    // Chunks a player should have loaded, nearest first.
    std::vector<world::ChunkCoord> chunksNear(net::PlayerId player) const;

    const world::World& world() const;
    const worldgen::Generator& generator() const;
    net::Tick currentTick() const;
    f32 tickSeconds() const { return 1.0f / static_cast<f32>(m_config.tickRateHz); }
    const SimConfig& config() const { return m_config; }

    // Server-side creatures (spawning, AI, debug stats).
    creatures::CreatureSystem& creatureSystem();
    const creatures::CreatureSystem& creatureSystem() const;

    // Day and night. The clock counts ticks and is saved with the world; time
    // of day = (dayClock % dayLengthTicks) / dayLengthTicks.
    u32 dayClock() const;
    u32 dayLengthTicks() const;   // 0 = no cycle
    f32 timeOfDay() const;        // 0 sunrise, 0.25 noon, 0.5 sunset, 0.75 midnight
    f32 daylight() const;         // world::daylightAt(timeOfDay()); 1 with no cycle
    u32 dayNumber() const;        // whole days since the world began, from 0
    // Moves the clock forward to the next moment it reads timeOfDay (beds skip
    // to morning; commands set the time). Never runs it backwards.
    void setTimeOfDay(f32 timeOfDay);

    // Hurts a player. At 0 health the player respawns at their bed (if it is
    // still there) or the world spawn with full health (deaths counts it). Fluids (drowning, lava) and creatures use this.
    void damagePlayer(net::PlayerId player, u16 amount, creatures::DamageCause cause);

    // Status effects on a player or creature entity. applyEffect returns
    // false if there is no such living entity (or the grant is None);
    // instant effects heal or hurt at once. effects() is null for an entity
    // with none (or that does not exist). /effect uses these.
    bool applyEffect(net::EntityId target, const items::EffectGrant& grant);
    const items::EffectState* effects(net::EntityId target) const;
    void clearEffects(net::EntityId target);

    // Difficulty and game rules (dc/world/rules.hpp). Changing them announces
    // the change in chat; Peaceful removes every monster on the next tick.
    world::Difficulty difficulty() const;
    void setDifficulty(world::Difficulty difficulty);
    const world::GameRules& rules() const;
    void setRules(const world::GameRules& rules);
    bool cheatsAllowed() const;
    void setCheatsAllowed(bool allowed);

    // Chat. runCommand runs one line as if `sender` typed it (leading '/'
    // optional; kInvalidPlayer = the server console, which may always cheat);
    // replies also go to the sender's chat. say() queues a message for the
    // next TickResult (fromName is filled in from `from` when empty).
    CommandResult runCommand(net::PlayerId sender, std::string_view line);
    void say(net::ChatMessage message);
    // Built-in commands (help, list, msg, me, seed, give, tp, kill, gamerule,
    // difficulty, ...); modules add their own here.
    CommandRegistry& commands();
    // A connected player by name (case-insensitive), or null.
    const PlayerInfo* findPlayer(std::string_view name) const;
    // Moves a player (feet position) and resets their velocity; the client
    // snaps there through its next ack.
    void teleport(net::PlayerId player, vec3 feet);

    // Game modes, statistics and advancements (workstream Q2).
    bool hardcore() const;
    // Switches a player's mode (announced to them; spectators drop any open
    // container, creative and spectator players are healed and stop drowning).
    void setGameMode(net::PlayerId player, world::GameMode mode);
    // Bumps one statistic (dc/items/progress.hpp names); modules call this for
    // their own events (trades, breeding, brewing ...). Advancements whose
    // needs are now met are awarded at the end of the tick.
    void addStat(net::PlayerId player, std::string_view key, u64 amount = 1);
    // Awards or takes back an advancement by name (/advancement); false if
    // unknown or nothing changed. Granting skips its needs but not its parent.
    bool grantAdvancement(net::PlayerId player, std::string_view name);
    bool revokeAdvancement(net::PlayerId player, std::string_view name);

    // Items lying in the world (for tests and debug views).
    struct DroppedItem {
        net::EntityId entity = net::kInvalidEntity;
        vec3 position{0.0f};
        vec3 velocity{0.0f};
        items::ItemStack stack;
    };
    std::vector<DroppedItem> droppedItems() const;

    // Arrows in flight or stuck in blocks (for tests and debug views).
    struct Projectile {
        net::EntityId entity = net::kInvalidEntity;
        vec3 position{0.0f};
        vec3 velocity{0.0f};     // zero once stuck
        net::PlayerId owner = net::kInvalidPlayer;
        items::ItemId item = items::kNoItem;
        u16 damage = 0;
        bool stuck = false;
    };
    std::vector<Projectile> projectiles() const;

    // The final boss fight (dc/sim/boss.hpp). Its fireballs are also listed in
    // projectiles() (owner kInvalidPlayer).
    BossStatus bossStatus() const;

    // Writes dirty chunks, metadata, sign text, furnaces, campfires, chests,
    // brewing stands, the boss (defeated or not), kept creatures (pets, bred and fed animals:
    // creatures::SavedCreature) and players (inventory, position, hunger, bed,
    // effects; keyed by name, restored by addPlayer; game mode, statistics and
    // advancements in progress.dcp) to config.saveDir.
    bool save();

private:
    struct Impl;
    SimConfig m_config;
    std::unique_ptr<Impl> m_impl;
};

// Wire form of an inventory.
net::InventorySnapshot snapshotOf(net::PlayerId player, const items::Inventory& inventory);

// Chunk coordinates within `radius` chunks of `centre` (a sphere), nearest first.
std::vector<world::ChunkCoord> chunksInRadius(world::ChunkCoord centre, i32 radius);

} // namespace dc::sim
