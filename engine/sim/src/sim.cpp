// The authoritative simulation (WS8).
//
// Each tick: apply player commands in sequence order (one movement step per
// command, the same stepMovement() clients predict with), validate and apply
// block edits, then stream chunks in around players and out when no player is
// near. The sim never trusts a client: positions come only from its own
// movement step and every edit is checked for reach, support and overlap.

#include "dc/sim/sim.hpp"
#include "dc/world/day_cycle.hpp"
#include "dc/world/doors.hpp"

#include "dc/core/file.hpp"
#include "dc/core/hash.hpp"
#include "dc/core/log.hpp"
#include "dc/items/armor.hpp"
#include "dc/items/enchant.hpp"
#include "dc/items/player_save.hpp"
#include "dc/items/tools.hpp"
#include "dc/core/profile.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/shapes.hpp"
#include "dc/world/region.hpp"
#include "dc/world/signs.hpp"

#include "alchemy.hpp"
#include "builtin_commands.hpp"
#include "chests.hpp"
#include "circuit_sim.hpp"
#include "structure_sim.hpp"
#include "boss_sim.hpp"
#include "combat.hpp"
#include "husbandry.hpp"
#include "chunk_loader.hpp"
#include "fluid_sim.hpp"
#include "progress_tracker.hpp"

#include <algorithm>
#include <format>
#include <sstream>
#include <tuple>
#include <optional>
#include <tuple>
#include <cmath>
#include <format>
#include <unordered_map>
#include <unordered_set>

namespace dc::sim {
namespace {

// A line a player typed: '/' runs a command, anything else is chat for everyone.
void chatFrom(Sim& sim, net::PlayerId player, std::string_view line) {
    const std::string text = net::sanitizeChat(line);
    if (text.empty())
        return;
    if (text[0] == '/') {
        sim.runCommand(player, text);
        return;
    }
    sim.say({net::ChatKind::Chat, player, net::kInvalidPlayer, "", text});
}

// rules.dcr: "difficulty normal", "cheats false" and one "<gamerule> <value>"
// per line. Unknown lines are ignored (older or newer builds).
std::string encodeRules(const SimConfig& c) {
    std::string out = "# Dante's Cube world rules\n";
    out += std::format("difficulty {}\ncheats {}\nhardcore {}\n", world::difficultyName(c.difficulty),
                       c.cheats ? "true" : "false", c.hardcore ? "true" : "false");
    for (std::string_view name : world::gameRuleNames())
        out += std::format("{} {}\n", name, *world::gameRuleValue(c.rules, name));
    return out;
}

void decodeRules(std::string_view text, SimConfig& c) {
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string key, value;
        if (!(words >> key >> value) || key[0] == '#')
            continue;
        if (key == "difficulty") {
            if (auto d = world::parseDifficulty(value))
                c.difficulty = *d;
        } else if (key == "cheats") {
            c.cheats = value == "true";
        } else if (key == "hardcore") {
            c.hardcore = c.hardcore || value == "true"; // a hardcore world stays one
        } else {
            world::setGameRule(c.rules, key, value);
        }
    }
}

constexpr u32 kMaxGeneratePerTick = 64;  // chunk generation budget per tick
constexpr u32 kUnloadIntervalTicks = 30; // how often far chunks are dropped
constexpr i32 kUnloadMarginChunks = 1;   // hysteresis beyond the view radius
constexpr f32 kRestHeight = 0.01f;       // dropped items rest this far above the block below
constexpr f32 kNightStarts = 0.5f;  // time of day (sunset) from which a bed lets you sleep
constexpr f32 kSleepSeconds = 3.0f; // everyone asleep this long skips to sunrise
constexpr f32 kBreakPickupDelaySeconds = 0.6f; // a broken block's drop lies visible this long before pickup

// A small hop out of the broken block, sideways by a direction hashed from
// the voxel so every server agrees and neighbouring drops spread apart.
vec3 breakPopVelocity(ivec3 v, u32 index = 0) {
    u32 h = static_cast<u32>(v.x) * 73856093u ^ static_cast<u32>(v.y) * 19349663u ^ static_cast<u32>(v.z) * 83492791u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    // Later drops of the same break fan out at golden-angle steps.
    const f32 angle = static_cast<f32>(h & 0xFFFFu) * (6.2831853f / 65536.0f) + static_cast<f32>(index) * 2.3999632f;
    return {std::cos(angle) * 1.2f, 3.5f, std::sin(angle) * 1.2f};
}
constexpr f32 kGrassSpreadMinSeconds = 10.0f; // bare dirt beside grass turns green after 10..40 s
constexpr f32 kGrassSpreadMaxSeconds = 40.0f;
constexpr f32 kGrassDieMinSeconds = 4.0f; // grass under a block or water turns to dirt after 4..12 s
constexpr f32 kGrassDieMaxSeconds = 12.0f;
constexpr u32 kGrowScansPerTick = 4;     // saved chunks searched for saplings per tick
constexpr u32 kFluidScansPerTick = 8;    // newly loaded chunks checked for exposed fluid per tick
constexpr u32 kDrownIntervalTicks = 30;  // one drowning hit per second at zero breath
constexpr f32 kSafeFallMetres = 3.0f;    // falls up to this far never hurt

// One point per metre past three, rounded up (a 4 m drop costs half a heart).
u16 fallDamageFor(f32 metres) {
    const f32 over = metres - kSafeFallMetres;
    return over > 1e-3f ? static_cast<u16>(std::ceil(over - 1e-3f)) : u16{0};
}

constexpr u16 kDrownDamage = 1;
constexpr u32 kLavaIntervalTicks = 15;   // lava burns twice a second
constexpr i32 kMapLookUp = 96;           // maps survey from this far above a carrier's feet
constexpr i32 kMapLookDown = 128;        // ... down to this far below
constexpr u16 kLavaDamage = 2;
constexpr u16 kBreathRefillPerTick = 10; // a full breath refills in one second

struct NearCache {
    world::ChunkCoord centre;
    i32 radius = -1;
    std::vector<world::ChunkCoord> chunks;
};

net::SlotState slotStateOf(const items::ItemStack& st) {
    net::SlotState s{st.item, st.count, st.instance, st.wear};
    for (u32 i = 0; i < items::kMaxEnchants && i < net::kSlotEnchants; ++i) {
        s.enchants[2 * i] = st.enchants[i].id;
        s.enchants[2 * i + 1] = st.enchants[i].level;
    }
    s.repairCost = st.repairCost;
    return s;
}

struct VoxelHash {
    usize operator()(ivec3 v) const {
        return static_cast<usize>(static_cast<u32>(v.x) * 73856093u ^ static_cast<u32>(v.y) * 19349663u ^
                                  static_cast<u32>(v.z) * 83492791u);
    }
};

u8 gauge(f32 value, f32 total) {
    if (!(total > 0.0f))
        return 0;
    return static_cast<u8>(std::clamp(value / total, 0.0f, 1.0f) * 255.0f + 0.5f);
}

bool isAxisNormal(ivec3 n) {
    const ivec3 a = glm::abs(n);
    return a.x <= 1 && a.y <= 1 && a.z <= 1 && a.x + a.y + a.z == 1;
}

} // namespace

struct Sim::Impl {
    Impl(const world::BlockRegistry& r, const SimConfig& c)
        : registry(r), world(r), generator(r, c.seed, c.generator), fluids(r) {
        creatures::CreatureConfig cc = c.creatures;
        if (!c.spawnCreatures) { // creatures still live and think; only natural spawning is off
            cc.capPerPlayer.fill(0);
            cc.maxVillagersPerSettlement = 0;
        }
        creatures::CreatureEnv env;
        env.world = &world;
        env.generator = &generator;
        env.allocateId = [this] { return nextEntity++; };
        env.damagePlayer = [this](net::PlayerId id, u16 amount, creatures::DamageCause cause) {
            if (PlayerInfo* p = findPlayer(id))
                damagePlayer(*p, amount, cause);
        };
        env.pushPlayer = [this](net::PlayerId id, vec3 impulse) {
            if (PlayerInfo* p = findPlayer(id)) {
                if (alchemy && alchemy->blocking(*p))
                    impulse *= 0.5f; // a raised shield takes half the push
                p->move.velocity.x = impulse.x;
                p->move.velocity.z = impulse.z;
                p->move.velocity.y = std::max(p->move.velocity.y, impulse.y);
                p->move.onGround = false;
            }
        };
        env.settlements = c.spawnCreatures ? c.settlements.get() : nullptr;
        env.seed = c.seed.value;
        env.daylight = [this] {
            return dayLength > 0 ? dc::world::daylightAt(dc::world::timeOfDayAt(dayClock, dayLength)) : 1.0f;
        };
        creatureSystem = std::make_unique<creatures::CreatureSystem>(std::move(env), cc);
    }

    const world::BlockRegistry& registry;
    // Day/night clock (ticks) and day length in ticks (0 = no cycle).
    u32 dayClock = 0;
    u32 sleepTicks = 0; // how long every player has been asleep
    u32 dayLength = 0;
    world::World world;
    worldgen::Generator generator;
    FluidSim fluids;
    world::FluidBlocks fluidIds = world::findFluidBlocks(registry);
    world::DoorTable doors{registry}; // dc/world/doors.hpp: use toggles, place and break take both halves
    CircuitSim circuits{registry};    // wires, logic blocks, lamps, pistons, hoppers (docs/circuits.md)
    std::vector<world::ChunkCoord> fluidScan; // loaded chunks waiting for FluidSim::onChunkLoaded
    // Growing blocks (saplings; SimConfig::growth): a timer per block, found
    // when placed or when a chunk loads (growScan), never saved.
    struct Growing {
        ivec3 voxel;
        world::BlockId block = world::kInvalidBlock;
        net::Tick due = 0;
    };
    std::vector<Growing> growing;
    std::vector<world::ChunkCoord> growScan;  // loaded chunks waiting to be searched for growing blocks
    std::vector<bool> growable;               // per block id, from GrowthRules::grows
    u64 growRng = 0;
    std::vector<std::pair<ivec3, world::BlockId>> grown; // scratch
    // Grass regrowth (found by block name, so worlds without grass skip it):
    // bare dirt beside grass turns to grass after a while, grass under an
    // opaque block or a fluid turns back to dirt. Only soil next to changes
    // (player edits, grass that just spread) is watched, so untouched
    // generated terrain stays as it was made. Not saved, like growth timers.
    struct SoilWatch {
        ivec3 voxel;
        net::Tick due = 0;
    };
    std::vector<SoilWatch> soil;
    world::BlockId dirtId = world::kInvalidBlock;
    world::BlockId grassId = world::kInvalidBlock;
    u64 soilRng = 0;
    std::vector<PlayerInfo> players;
    std::unordered_map<net::PlayerId, f32> yaw;
    std::unordered_map<net::PlayerId, f32> damageCarry; // armour: damage fraction not yet taken
    std::unordered_map<net::PlayerId, NearCache> near;
    std::vector<net::EntityId> pendingDespawn;
    // Chunks changed by players since they were last written. Without a save
    // directory they stay loaded for the whole session so edits are never lost.
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> editedChunks;
    std::unique_ptr<world::RegionStore> store; // null when SimConfig::saveDir is empty
    // Background loading and generation (SimConfig::chunkWorkerThreads > 0),
    // started on the first tick so every feature pass is in the generator.
    std::unique_ptr<ChunkLoader> loader;
    std::vector<ChunkLoader::Loaded> loaded; // scratch
    std::vector<net::PlayerCommand> sorted; // scratch
    std::vector<world::ChunkCoord> dirty;   // scratch
    std::vector<net::PlayerId> inventoryDirty; // to replicate after this tick
    struct Dropped {
        Sim::DroppedItem item;
        net::Tick pickableAt = 0;
        net::Tick expiresAt = 0;
    };
    std::vector<Dropped> dropped;
    // Experience orbs lying in the world (EntityKind::XpOrb).
    struct Orb {
        Sim::XpOrb orb;
        vec3 velocity{0.0f};
        net::Tick expiresAt = 0;
    };
    std::vector<Orb> orbs;
    u64 xpRng = 0x5EED;
    u64 nextXpRoll() { return xpRng = mix64(xpRng + 0x9E3779B97F4A7C15ull); }
    void dropXp(vec3 at, u32 points) {
        for (u16 size : items::splitXpOrbs(points)) {
            const u64 r = nextXpRoll();
            const f32 ang = static_cast<f32>(r & 0xFFFF) * (6.2831853f / 65536.0f);
            Orb o;
            o.orb.entity = nextEntity++;
            o.orb.position = at;
            o.orb.points = size;
            o.velocity = vec3(std::cos(ang) * 1.0f, 3.0f, std::sin(ang) * 1.0f);
            o.expiresAt = tick + std::max(1u, ticksFor(config->xpOrbLifetimeSeconds));
            orbs.push_back(o);
        }
    }
    // Points go to Mend gear first (held item, then worn pieces), 2 durability
    // per point, then to the player's total.
    void giveXp(PlayerInfo& p, u32 points) {
        if (points == 0)
            return;
        if (config->content) {
            const items::Content& content = *config->content;
            const u32 order[] = {p.selectedSlot, items::kFirstArmorSlot, items::kFirstArmorSlot + 1,
                                 items::kFirstArmorSlot + 2, items::kFirstArmorSlot + 3};
            for (u32 slot : order) {
                if (points == 0)
                    break;
                items::ItemStack st = p.inventory.slot(slot);
                if (st.empty() || st.wear == 0 || !items::enchantLevel(st, items::EnchantId::Mend))
                    continue;
                (void)content;
                const u32 fix = std::min<u32>(st.wear, points * items::kMendPerXp);
                st.wear = static_cast<u16>(st.wear - fix);
                points -= std::min(points, (fix + items::kMendPerXp - 1) / items::kMendPerXp);
                p.inventory.setSlot(slot, st);
                markInventory(p.id);
            }
        }
        p.xp += points;
    }
    void stepOrbs(f32 dt);
    // Players who left (or were loaded from the save), by name, waiting to rejoin.
    std::unordered_map<std::string, items::SavedPlayer> savedPlayers;
    net::Tick tick = 0;
    net::PlayerId nextPlayer = 1;
    net::EntityId nextEntity = 1;
    std::unique_ptr<creatures::CreatureSystem> creatureSystem; // after the world it reads
    std::unique_ptr<Combat> combat;                            // made in Sim::Sim (needs the config)
    std::unique_ptr<Alchemy> alchemy;                          // effects, potions, shields (Sim::Sim)
    std::unique_ptr<Husbandry> husbandry;                      // using items on animals, eggs, kept creatures
    std::unique_ptr<StructureSim> structures;                  // loot chests and spawners; made in Sim::Sim
    std::unique_ptr<BossSim> boss;                             // the final boss fight; made in Sim::Sim
    std::vector<creatures::Observer> observers;               // scratch

    // Chat and commands (workstream Q1).
    std::vector<net::ChatMessage> chat;       // queued for the next TickResult
    CommandRegistry commands;
    std::array<u16, creatures::kSpawnCategoryCount> baseCaps{}; // CreatureConfig caps before rules
    std::unordered_map<net::PlayerId, f32> peacefulRegen;      // seconds towards the next heal
    std::vector<net::EntityState> creatureScratch;
    std::filesystem::path rulesFile() const { return config->saveDir / "rules.dcr"; }
    // Natural spawning caps from the difficulty and doMobSpawning.
    void applySpawnCaps() {
        std::array<u16, creatures::kSpawnCategoryCount> caps = baseCaps;
        if (!config->rules.doMobSpawning)
            caps.fill(0);
        if (!world::monstersAllowed(config->difficulty))
            caps[static_cast<usize>(creatures::SpawnCategory::Monster)] = 0;
        creatureSystem->setSpawnCaps(caps);
    }
    // Peaceful: monsters vanish (checked twice a second) and health refills.
    void stepPeaceful(f32 dt) {
        if (world::monstersAllowed(config->difficulty))
            return;
        if (tick % 15 == 0) {
            creatureScratch.clear();
            creatureSystem->appendStates(creatureScratch);
            for (const net::EntityState& e : creatureScratch)
                if (e.kind == net::EntityKind::Monster)
                    creatureSystem->despawn(e.id);
        }
        if (!config->rules.naturalRegeneration)
            return;
        for (PlayerInfo& p : players) {
            if (p.health >= p.maxHealth) {
                peacefulRegen[p.id] = 0.0f;
                continue;
            }
            f32& t = peacefulRegen[p.id];
            t += dt;
            if (t >= world::kPeacefulRegenSeconds) {
                t -= world::kPeacefulRegenSeconds;
                ++p.health;
            }
        }
        for (PlayerInfo& p : players) { // and the food bar fills back up
            if (p.hunger.food < items::kMaxFood && tick % static_cast<net::Tick>(ticksFor(world::kPeacefulRegenSeconds)) == 0)
                ++p.hunger.food;
        }
    }

    mutable std::optional<vec3> spawnCache;
    // World spawn: the dry, flat spot nearest the origin (found once, from the
    // generator alone, so every server with the same seed agrees).
    vec3 spawnPoint() const {
        if (!spawnCache)
            spawnCache = findDrySpawn();
        return *spawnCache;
    }
    vec3 findDrySpawn() const;

    // The one damage path for players (creatures, fluids, falls). Death respawns
    // at the world spawn with full health; the client snaps to it through its ack.
    void damagePlayer(PlayerInfo& p, u16 amount, creatures::DamageCause cause) {
        using creatures::DamageCause;
        const world::GameRules& rules = config->rules;
        // Creative and spectator players can't be hurt (only /kill reaches them).
        if (!world::canBeHurt(p.mode) && cause != DamageCause::Generic)
            return;
        if ((cause == DamageCause::Fall && !rules.fallDamage) || (cause == DamageCause::Drown && !rules.drowningDamage) ||
            ((cause == DamageCause::Lava || cause == DamageCause::Fire) && !rules.fireDamage))
            return;
        // Monsters hit harder or softer with the difficulty (Normal = their base damage).
        if (cause == DamageCause::Creature)
            amount = world::monsterDamage(config->difficulty, amount);
        if (amount == 0)
            return;
        if (cause == creatures::DamageCause::Creature && alchemy && alchemy->shieldStopsCreature(p, amount))
            return; // a raised shield took it
        if (alchemy)
            amount = alchemy->filterDamage(p, amount, cause); // resistance, fire resistance
        if (amount == 0)
            return;
        if (cause == creatures::DamageCause::Creature) {
            // A brief grace after each monster hit, so a pack can't stun-lock you.
            if (p.immuneSeconds > 0.0f)
                return;
            p.immuneSeconds = config->hurtImmunitySeconds;
        }
        if (cause == creatures::DamageCause::Creature && config->content)
            bramble(p);
        amount = armorAbsorb(p, amount, cause);
        if (amount == 0)
            return;
        exhaust(p, items::kExhaustHurt);
        tracker->hurt(p, std::min(amount, p.health));
        if (amount < p.health) {
            p.health = static_cast<u16>(p.health - amount);
            return;
        }
        ++p.deaths;
        DC_LOG_INFO("sim: player {} died (cause {})", p.id, static_cast<int>(cause));
        chat.push_back({net::ChatKind::System, net::kInvalidPlayer, net::kInvalidPlayer, "",
                        p.name + " " + std::string(deathMessage(cause))});
        tracker->died(p, causeName(cause));
        returnStation(p); // a station's inputs go back first (and spill with the rest)
        if (!rules.keepInventory) {
            dropInventory(p);
            if (p.xp > 0)
                dropXp(deathDropSpot(p), items::xpDroppedOnDeath(p.xp));
            p.xp = 0;
        }
        if (config->hardcore) {
            // One life: the player stays where they fell, as a spectator.
            p.mode = world::GameMode::Spectator;
            p.containerOpen = false;
            p.health = p.maxHealth;
            p.breath = kMaxBreathTicks;
            p.hunger = items::HungerState{};
            p.eatSeconds = 0.0f;
            p.move.velocity = vec3(0.0f);
            p.attackCooldown = p.drawSeconds = p.immuneSeconds = 0.0f;
            chat.push_back({net::ChatKind::System, net::kInvalidPlayer, net::kInvalidPlayer, "",
                            p.name + " has no lives left and now watches as a spectator"});
            return;
        }
        p.health = p.maxHealth;
        p.breath = kMaxBreathTicks;
        p.hunger = items::HungerState{};
        p.eatSeconds = 0.0f;
        p.move = world::MoveState{};
        fallPeak.erase(p.id);
        lastSafe.erase(p.id);
        p.move.position = spawnPoint();
        p.sleeping = false;
        if (p.hasBed) {
            if (const std::optional<vec3> at = bedSpawn(p.bed))
                p.move.position = *at;
            else {
                p.hasBed = false; // the bed is gone: back to the world spawn from now on
                chat.push_back({net::ChatKind::System, net::kInvalidPlayer, p.id, "",
                                "Your bed was missing, so you woke at the world spawn"});
            }
        }
        p.attackCooldown = p.drawSeconds = p.immuneSeconds = 0.0f;
        items::clearEffects(p.effects);
        p.shieldUpSeconds = p.shieldDisabledSeconds = 0.0f;
    }

    // Stat names for killed_by.<cause> when no creature is known.
    static std::string_view causeName(creatures::DamageCause cause) {
        using creatures::DamageCause;
        switch (cause) {
        case DamageCause::Fall: return "fall";
        case DamageCause::Drown: return "drowning";
        case DamageCause::Lava: return "lava";
        case DamageCause::Fire: return "fire";
        case DamageCause::Creature: return "monster";
        case DamageCause::Suffocate: return "suffocation";
        case DamageCause::Melee: return "player";
        case DamageCause::Projectile: return "arrow";
        case DamageCause::Generic: break;
        }
        return "other";
    }

    // Bramble on worn armour hurts the nearest monster (the one that hit).
    std::vector<creatures::Target> brambleTargets; // scratch
    void bramble(PlayerInfo& p) {
        const u16 back = items::brambleDamage(p.inventory.armor(), nextXpRoll());
        if (back == 0)
            return;
        const vec3 centre = p.move.position + vec3(0.0f, 0.9f, 0.0f);
        creatureSystem->query(centre, 3.5f, brambleTargets);
        const creatures::Target* best = nullptr;
        f32 bestD = 1e9f;
        for (const creatures::Target& t : brambleTargets) {
            const f32 d = glm::distance((t.min + t.max) * 0.5f, centre);
            if (t.kind == net::EntityKind::Monster && d < bestD) {
                bestD = d;
                best = &t;
            }
        }
        if (!best)
            return;
        creatures::Hit h;
        h.amount = back;
        h.cause = creatures::DamageCause::Melee;
        h.from = p.move.position;
        h.knockback = 1.0f;
        h.attacker = p.id;
        creatureSystem->hit(best->id, h);
    }

    static std::string_view deathMessage(creatures::DamageCause cause) {
        using creatures::DamageCause;
        switch (cause) {
        case DamageCause::Fall: return "fell from a high place";
        case DamageCause::Drown: return "drowned";
        case DamageCause::Lava: return "tried to swim in lava";
        case DamageCause::Fire: return "burned to death";
        case DamageCause::Creature: return "was slain by a monster";
        case DamageCause::Suffocate: return "suffocated in a wall";
        case DamageCause::Melee: return "was slain by another player";
        case DamageCause::Projectile: return "was shot";
        case DamageCause::Generic: break;
        }
        return "died";
    }

    // Death without keepInventory: everything (worn armour too) spills where
    // the player died, like a broken chest.
    // Where a dying player's things spill: where they fell, unless that is in
    // lava; then the last solid ground they stood on out of the lava (within
    // kSafeDropReach metres), so the drops can be walked back to.
    vec3 deathDropSpot(const PlayerInfo& p) const {
        constexpr f32 kSafeDropReach = 48.0f;
        const vec3 here = p.move.position + vec3(0.0f, 0.5f, 0.0f);
        const world::Immersion imm = world::playerImmersion(p.move, [this](ivec3 v) { return fluid(v); });
        if (imm.fluid != world::Fluid::Lava && fluid(world::voxelAt(p.move.position)) != world::Fluid::Lava)
            return here;
        const auto it = lastSafe.find(p.id);
        if (it == lastSafe.end() || glm::distance(it->second, p.move.position) > kSafeDropReach)
            return here;
        return it->second + vec3(0.0f, 0.5f, 0.0f);
    }

    void dropInventory(PlayerInfo& p) {
        if (!config->content)
            return;
        const vec3 at = deathDropSpot(p);
        const bool safe = at != p.move.position + vec3(0.0f, 0.5f, 0.0f);
        u32 n = 0;
        for (u32 i = 0; i < items::kTotalSlots; ++i) {
            const items::ItemStack st = p.inventory.slot(i);
            if (st.empty())
                continue;
            const f32 a = static_cast<f32>(n++) * 2.399963f; // golden angle: spread around the spot
            const f32 spread = safe ? 0.0f : 1.5f; // on the safe spot they stay put (no rolling back in)
            spawnDropped(at, vec3(std::cos(a) * spread, safe ? 0.0f : 3.0f, std::sin(a) * spread), st,
                         config->dropPickupDelaySeconds);
            p.inventory.setSlot(i, {});
        }
        if (n > 0)
            markInventory(p.id);
    }

    // Worn armour (dc/items/armor.hpp): hits are cut by defense and wear every
    // worn piece; lava and fire by fire protection. The fraction left over is
    // carried per player, so many small hits still add up. Falls go through
    // armour but Featherfall (and Guard) enchantments cut them; drowning and
    // suffocation go straight through.
    u16 armorAbsorb(PlayerInfo& p, u16 amount, creatures::DamageCause cause) {
        using creatures::DamageCause;
        const bool hit = cause == DamageCause::Creature || cause == DamageCause::Melee ||
                         cause == DamageCause::Projectile;
        const bool fire = cause == DamageCause::Lava || cause == DamageCause::Fire;
        const bool fall = cause == DamageCause::Fall;
        if (!config->content || (!hit && !fire && !fall))
            return amount;
        const items::Content& content = *config->content;
        const items::ArmorTotals worn = items::wornArmor(content.items, p.inventory);
        if (worn.pieces == 0)
            return amount;
        const f32 raw = static_cast<f32>(amount);
        f32 left = hit ? items::armorReducedDamage(raw, worn) : fire ? items::fireReducedDamage(raw, worn) : raw;
        // Enchantments (Guard, Emberward, Arrowward, Featherfall) cut what armour left.
        const items::HitKind kind = cause == DamageCause::Projectile ? items::HitKind::Projectile
                                    : hit                            ? items::HitKind::Attack
                                    : fire                           ? items::HitKind::Fire
                                                                     : items::HitKind::Fall;
        left = items::protectionReducedDamage(left, items::protectionFactor(p.inventory.armor(), kind));
        if (hit) {
            const u16 wear = items::armorWearForHit(raw);
            for (u32 i = items::kFirstArmorSlot; i < items::kTotalSlots; ++i) {
                items::ItemStack st = p.inventory.slot(i);
                if (st.empty())
                    continue;
                p.inventory.setSlot(i, items::addWear(content, st, wear) ? items::ItemStack{} : st);
            }
            markInventory(p.id);
        }
        f32& carry = damageCarry[p.id];
        carry += left;
        const f32 whole = std::floor(carry + 1e-4f); // 10 * 0.2 is 1.99999 in floats
        carry -= whole;
        return static_cast<u16>(std::min(whole, 65535.0f));
    }

    PlayerInfo* findPlayer(net::PlayerId id) {
        for (PlayerInfo& p : players)
            if (p.id == id)
                return &p;
        return nullptr;
    }

    const std::vector<world::ChunkCoord>& nearList(const PlayerInfo& p, i32 radius) {
        NearCache& c = near[p.id];
        const world::ChunkCoord centre = world::chunkOf(world::voxelAt(p.move.position));
        if (c.radius != radius || !(c.centre == centre)) {
            c.centre = centre;
            c.radius = radius;
            c.chunks = chunksInRadius(centre, radius);
        }
        return c.chunks;
    }

    // Unloaded chunks are solid to the sim, so nobody falls into ungenerated space.
    bool solid(ivec3 v) const {
        if (!world.hasChunk(world::chunkOf(v)))
            return true;
        return registry.isSolid(world.getBlock(v));
    }
    world::Fluid fluid(ivec3 v) const { return world::fluidAt(world, v); }

    void tickBreath(PlayerInfo& p, net::Tick now);

    // Hold-to-break timing and the held item's swing, per player.
    struct MiningState {
        f32 heldSeconds = 0.0f;   // attack held since the last accepted break
        bool held = false;
        u32 swingTicks = 0;       // ticks since the last swing
        u8 swings = 0;            // replicated in EntityState::anim
    };
    std::unordered_map<net::PlayerId, MiningState> mining;
    static constexpr u32 kSwingTicks = 8; // one swing per ~0.27 s while attack is held
    void trackAttack(PlayerInfo& p, bool attack, f32 dt) {
        MiningState& m = mining[p.id];
        if (attack) {
            if (!m.held || ++m.swingTicks >= kSwingTicks) {
                m.swings = static_cast<u8>((m.swings + 1) & net::kAnimSwingMask);
                m.swingTicks = 0;
            }
            m.heldSeconds += dt;
        }
        m.held = attack;
    }
    bool applyTill(PlayerInfo& p, const net::EditRequest& e, net::BlockEdit& out);
    // Bone meal (an item tagged "fertilizer") on a growing block or on grass.
    // Its edits go to sideEdits; false (nothing used up) where it does nothing.
    bool applyBoneMeal(PlayerInfo& p, const net::EditRequest& e);
    std::vector<net::BlockEdit> sideEdits; // edits a player's command made besides its own (bone meal)

    bool applyEdit(PlayerInfo& p, const net::EditRequest& e, net::BlockEdit& out);
    // Where the placer stood when they clicked: the client checks a place
    // against its state before the command's step, the server after it.
    world::MoveState moveBeforeStep{};
    bool pillarPlacement(const PlayerInfo& p, ivec3 at) const;
    // Sign text: the store (whole world, saved to signs.dcs) and this tick's changes.
    world::SignStore signs;
    // The world map (workstream P): columns surveyed around players who carry
    // a map, a few rows of each player's square per tick (mapRow: the next one).
    world::MapStore map;
    std::unordered_map<net::PlayerId, i32> mapRow;
    std::filesystem::path mapFile() const { return config->saveDir / "map.dcm"; }
    void tickMap();
    std::vector<world::SignText> signChanges;
    std::vector<world::SignText> generatedScratch;
    void applySign(const PlayerInfo& p, const net::SignEditRequest& req);
    void addGeneratedSigns(world::ChunkCoord c);
    void addGeneratedChests(world::ChunkCoord c);
    // Text on voxels that stopped being signs (broken, replaced, washed away) goes.
    void dropStaleSigns(std::span<const net::BlockEdit> edits) {
        for (const net::BlockEdit& e : edits)
            if (!world::isSign(registry.info(e.block)) && signs.erase(e.voxel))
                signChanges.push_back({e.voxel, {}});
    }
    std::filesystem::path signsFile() const { return config->saveDir / "signs.dcs"; }
    bool applyInventory(PlayerInfo& p, const net::InventoryRequest& req);
    bool stationNear(const PlayerInfo& p, world::BlockId station) const;
    void markInventory(net::PlayerId id) {
        if (std::find(inventoryDirty.begin(), inventoryDirty.end(), id) == inventoryDirty.end())
            inventoryDirty.push_back(id);
    }
    const SimConfig* config = nullptr;

    u32 ticksFor(f32 seconds) const { return static_cast<u32>(std::max(0.0f, seconds) * static_cast<f32>(config->tickRateHz)); }
    void spawnDropped(vec3 at, vec3 velocity, items::ItemStack stack, f32 pickupDelaySeconds);
    void stepDropped(f32 dt);
    items::SavedPlayer savedFrom(const PlayerInfo& p) const {
        items::SavedPlayer sp;
        sp.name = p.name;
        sp.hasHunger = true;
        sp.hunger = p.hunger;
        sp.hasPosition = true;
        sp.position = p.move.position;
        sp.selectedSlot = p.selectedSlot;
        sp.hasBed = p.hasBed;
        sp.bed = p.bed;
        sp.inventory = p.inventory;
        sp.effects = p.effects;
        sp.xp = p.xp;
        sp.enchantSeed = p.enchantSeed;
        // Items left in an open station count as carried.
        for (u32 i = 0; i < items::kStationOutput; ++i)
            if (!p.station[i].empty() && config->content)
                sp.inventory.add(config->content->items, p.station[i]);
        return sp;
    }
    std::filesystem::path playersFile() const { return config->saveDir / "players.dcp"; }
    // Statistics, advancements and game modes (workstream Q2).
    std::unique_ptr<ProgressTracker> tracker;
    std::unordered_map<std::string, items::SavedProgress> savedProgress; // players not here, by name
    std::filesystem::path progressFile() const { return config->saveDir / "progress.dcp"; }
    std::filesystem::path furnacesFile() const { return config->saveDir / "furnaces.dcf"; }
    std::filesystem::path brewingFile() const { return config->saveDir / "brewing.dcb"; }
    // Brewing stands by voxel, like furnaces (dc/items/brewing.hpp).
    std::unordered_map<ivec3, items::BrewingState, VoxelHash> brewing;
    // Who last had each stand open: credited with the "brewed" statistic.
    std::unordered_map<ivec3, net::PlayerId, VoxelHash> brewer;
    std::filesystem::path creaturesFile() const { return config->saveDir / "creatures.dck"; }
    std::filesystem::path campfiresFile() const { return config->saveDir / "campfires.dcf"; }

    // Hunger (dc/items/hunger.hpp): survival only.
    bool hungerOn() const { return config->content && config->hunger; }
    void exhaust(PlayerInfo& p, f32 amount) {
        if (hungerOn() && p.mode == world::GameMode::Survival) // Peaceful: no drain (dc/world/rules.hpp)
            items::addExhaustion(p.hunger, amount * world::hungerDrainScale(config->difficulty));
    }
    std::unordered_map<net::PlayerId, items::ItemId> eatingItem; // what eatSeconds counts towards
    std::unordered_map<net::PlayerId, f32> fireSeconds;          // standing in a campfire
    void movementExhaustion(PlayerInfo& p, const world::MoveState& before, const world::MoveInput& in);
    // Fall damage (Minecraft rules): the highest feet height since the player
    // last stood on the ground, water, a ladder or slow falling. Only players
    // that have touched the ground since joining, respawning or a teleport are
    // tracked, so a spawn drop or /tp never hurts.
    std::unordered_map<net::PlayerId, f32> fallPeak;
    // Where each player last stood on solid ground out of lava: a death in
    // lava spills the inventory there instead (playtest 2026-12-15: items
    // sank into the lava and were lost).
    std::unordered_map<net::PlayerId, vec3> lastSafe;
    void trackSafeSpot(const PlayerInfo& p);
    void trackFall(PlayerInfo& p, const world::MoveState& before);
    void stepEating(PlayerInfo& p, bool use, f32 dt);
    void tickHunger(PlayerInfo& p, f32 dt);
    void giveOrDrop(PlayerInfo& p, items::ItemStack st);

    // Campfires by voxel (made when food is first put on), ticked whether or
    // not their chunk is loaded, saved to campfires.dcf.
    std::unordered_map<ivec3, items::CampfireState, VoxelHash> campfires;
    bool useCampfire(PlayerInfo& p, const net::EditRequest& e);
    void dropCampfire(ivec3 voxel);
    void tickCampfires(f32 dt);
    std::filesystem::path chestsFile() const { return config->saveDir / "chests.dcc"; }
    std::filesystem::path structuresFile() const { return config->saveDir / "structures.dcs"; }
    std::filesystem::path bossFile() const { return config->saveDir / "boss.dcb"; }
    std::filesystem::path droppedFile() const { return config->saveDir / "dropped.dci"; }

    // Furnaces by voxel (made when first opened), ticked whether or not their
    // chunk is loaded; what each player was last sent about their open one.
    std::unordered_map<ivec3, items::FurnaceState, VoxelHash> furnaces;
    std::unordered_map<net::PlayerId, net::ContainerSnapshot> containerSent;
    // Chests and barrels by voxel (made when first opened, forgotten again
    // once empty and closed), saved to chests.dcc.
    std::unordered_map<ivec3, ChestSlots, VoxelHash> chests;
    bool isChestAt(ivec3 v) const {
        return config->content && world.hasChunk(world::chunkOf(v)) && config->content->isChest(world.getBlock(v));
    }
    bool isStorageAt(ivec3 v) const {
        return config->content && world.hasChunk(world::chunkOf(v)) && config->content->isStorage(world.getBlock(v));
    }
    // The halves of the storage opened at `v`: one voxel, or a double chest's
    // two (lower x, then lower z, first).
    std::vector<ivec3> storageHalves(ivec3 v) const {
        std::vector<ivec3> out{v};
        if (isChestAt(v))
            if (const std::optional<ivec3> other = chestPartner(v, [this](ivec3 n) { return isChestAt(n); })) {
                out.push_back(*other);
                if (other->x < v.x || other->z < v.z)
                    std::swap(out[0], out[1]);
            }
        return out;
    }
    void dropChest(ivec3 voxel);
    void sweepChests();
    // Circuits and hoppers (docs/circuits.md).
    std::vector<world::Aabb> circuitBodies; // scratch: what stands on pressure plates
    bool hopperAt(ivec3 v) const {
        return world.hasChunk(world::chunkOf(v)) &&
               circuits.table().kind(world.getBlock(v)) == world::CircuitKind::Hopper;
    }
    // Slots a storage block holds: 5 for a hopper, 27 for a chest or barrel.
    u32 storageSlots(ivec3 v) const { return hopperAt(v) ? world::kHopperSlots : kChestSlots; }
    bool circuitImmovable(ivec3 v, world::BlockId b) const;
    void circuitBreak(ivec3 v, world::BlockId b, std::vector<net::BlockEdit>& edits);
    void circuitDoor(ivec3 bottom, bool open, std::vector<net::BlockEdit>& edits);
    void circuitPush(std::span<const ivec3> cells, ivec3 dir);
    void stepCircuits(std::vector<net::BlockEdit>& edits);
    // Moves one item from `from` (slots [0, fromCount)) into the container at `to`; false if nothing moved.
    bool hopperGive(ChestSlots& from, u32 fromCount, ivec3 to, bool fromAbove);
    bool hopperTake(ivec3 v, ChestSlots& into);
    void stepHoppers();
    // A container slot (net::kContainerSlotBase + i) or an inventory slot.
    // Stations (enchanting table, anvil, grindstone, smithing table): what
    // kind the open block is, None for furnaces and anything else.
    net::ContainerKind stationKind(const PlayerInfo& p) const {
        if (!p.containerOpen || !config->content || !world.hasChunk(world::chunkOf(p.container)))
            return net::ContainerKind::None;
        const items::Content& c = *config->content;
        const world::BlockId b = world.getBlock(p.container);
        if (c.isEnchantingTable(b))
            return net::ContainerKind::EnchantingTable;
        if (c.isAnvil(b))
            return net::ContainerKind::Anvil;
        if (c.isGrindstone(b))
            return net::ContainerKind::Grindstone;
        if (c.isSmithingTable(b))
            return net::ContainerKind::SmithingTable;
        return net::ContainerKind::None;
    }
    u32 bookshelvesAround(ivec3 table) const {
        const items::Content& c = *config->content;
        return items::countBookshelves([&](i32 dx, i32 dy, i32 dz) {
            const ivec3 v = table + ivec3(dx, dy, dz);
            if (!world.hasChunk(world::chunkOf(v)) || !c.isBookshelf(world.getBlock(v)))
                return false;
            // The block between the shelf and the table must be air.
            const ivec3 gap = table + ivec3(dx / 2, dy, dz / 2);
            return world.getBlock(gap) == world::kAir;
        });
    }
    items::StationResult stationResult(const PlayerInfo& p, net::ContainerKind kind) {
        const items::Content& c = *config->content;
        const items::ItemStack& a = p.station[items::kStationLeft];
        const items::ItemStack& b = p.station[items::kStationRight];
        switch (kind) {
        case net::ContainerKind::Anvil: return items::anvilResult(c, a, b);
        case net::ContainerKind::Grindstone: return items::grindstoneResult(c, a, b, mix64(p.enchantSeed ^ 0x6121D));
        case net::ContainerKind::SmithingTable: return items::smithingResult(c, a, b);
        default: return {};
        }
    }
    u32 stationSlots(net::ContainerKind kind) const {
        return kind == net::ContainerKind::EnchantingTable ? items::kEnchantTableSlots : items::kStationSlots;
    }
    bool enchant(PlayerInfo& p, u32 index);
    bool closeContainer(PlayerInfo& p);
    // Items left in a closed station go back to the inventory or fall at the player's feet.
    void returnStation(PlayerInfo& p) {
        for (u32 i = 0; i < items::kStationOutput; ++i) {
            items::ItemStack& st = p.station[i];
            if (st.empty())
                continue;
            const u32 left = config->content ? p.inventory.add(config->content->items, st) : st.count;
            if (left > 0) {
                items::ItemStack rest = st;
                rest.count = static_cast<u16>(left);
                spawnDropped(p.move.position + vec3(0.0f, 1.2f, 0.0f), vec3(0.0f, 1.0f, 0.0f), rest, config->dropPickupDelaySeconds);
            }
            st = {};
            markInventory(p.id);
        }
        p.station = {};
    }

    struct SlotRef {
        items::FurnaceState* furnace = nullptr; // furnace slot
        items::ItemStack* station = nullptr;    // station input slot
        ChestSlots* chest = nullptr;            // chest or barrel slot
        u32 index = 0;                          // inventory slot when all are null
        bool output = false;                    // a station's output preview
        items::BrewingState* stand = nullptr;   // brewing stand slot
    };
    std::optional<SlotRef> slotRef(PlayerInfo& p, u32 slot);
    items::ItemStack getSlot(const PlayerInfo& p, SlotRef r) {
        if (r.output)
            return stationResult(p, stationKind(p)).output;
        return r.furnace ? r.furnace->slots[r.index]
               : r.station ? *r.station
               : r.chest   ? (*r.chest)[r.index]
               : r.stand   ? r.stand->slots[r.index]
                           : p.inventory.slot(r.index);
    }
    void setSlot(PlayerInfo& p, SlotRef r, items::ItemStack st) {
        if (st.count == 0)
            st = {};
        if (r.furnace)
            r.furnace->slots[r.index] = st;
        else if (r.station)
            *r.station = st;
        else if (r.chest)
            (*r.chest)[r.index] = st;
        else if (r.stand)
            r.stand->slots[r.index] = st;
        else
            p.inventory.setSlot(r.index, st);
    }
    // Beds and buckets: Place with no block (see net::EditRequest).
    bool useBed(PlayerInfo& p, ivec3 bed);
    bool useDoor(PlayerInfo& p, ivec3 at, net::BlockEdit& out);
    // A door half changed at `at` (to `now`): its other half follows (sideEdits).
    void setDoorPartner(const PlayerInfo& p, ivec3 at, world::BlockId was, world::BlockId now);
    bool useBucket(PlayerInfo& p, const net::EditRequest& e, net::BlockEdit& out);
    // Where a player whose bed is at `bed` gets up: a free spot beside it, else on top.
    std::optional<vec3> bedSpawn(ivec3 bed) const;
    bool accepts(const PlayerInfo& p, SlotRef r, const items::ItemStack& st) const {
        if (r.output)
            return st.empty();
        if (r.stand)
            return items::brewingAccepts(*config->content, r.index, st);
        if (r.station && stationKind(p) == net::ContainerKind::EnchantingTable && r.index == items::kEnchantFuelSlot)
            return st.empty() || st.item == config->content->enchantFuel;
        return !r.furnace || items::furnaceAccepts(*config->content, r.index, st);
    }
    // Most a slot holds: the table's item slot and a brewing stand's bottle slots take one.
    u32 slotMax(const PlayerInfo& p, SlotRef r, items::ItemId item) const {
        if (r.stand && r.index < items::kBrewBottles)
            return 1;
        if (r.station && stationKind(p) == net::ContainerKind::EnchantingTable && r.index == items::kEnchantItemSlot)
            return 1;
        return config->content->items.maxStack(item);
    }
    void dropBrewing(ivec3 voxel);
    void tickBrewing(f32 dt);
    bool takeStationOutput(PlayerInfo& p, SlotRef dst);
    void smeltXp(PlayerInfo& p, const items::ItemStack& taken) {
        const items::Content& c = *config->content;
        for (items::RecipeId id : c.recipes.producing(taken.item)) {
            const items::Recipe& r = c.recipes.get(id);
            if (!r.smelting || r.xp <= 0.0f)
                continue;
            p.xpCarry += r.xp * static_cast<f32>(taken.count) / static_cast<f32>(std::max<u16>(1, r.output.count));
            const f32 whole = std::floor(p.xpCarry);
            p.xpCarry -= whole;
            if (whole >= 1.0f)
                dropXp(p.move.position + vec3(0.0f, 0.8f, 0.0f), static_cast<u32>(whole));
            return;
        }
    }
    bool containerMove(PlayerInfo& p, u32 from, u32 to, u32 count);
    bool openContainer(PlayerInfo& p, ivec3 voxel);
    bool withinReach(const PlayerInfo& p, ivec3 voxel, f32 reach) const;
    void dropFurnace(ivec3 voxel);
    void tickFurnaces(f32 dt);
    void containerUpdates(std::vector<net::ContainerSnapshot>& out);

    // Trading (dc/items/trading.hpp): one trader per villager anyone has
    // opened, and the villager each player is trading with.
    std::unordered_map<net::EntityId, items::TraderState> traders;
    std::unordered_map<net::PlayerId, net::EntityId> trading;
    struct VillagerView {
        creatures::CreatureInfo info;
        vec3 min{0.0f};
        vec3 max{0.0f};
    };
    std::optional<VillagerView> villager(net::EntityId id) const;
    bool canTradeWith(const PlayerInfo& p, const VillagerView& v) const;
    items::ProfessionId professionFor(const VillagerView& v) const;
    bool openTrade(PlayerInfo& p, net::EntityId entity);
    bool tradeWith(PlayerInfo& p, u16 offer, u32 times);
    void tickTraders(f32 dt);
    // Same rule for shaped collision (slabs, stairs, fences, ladders).
    world::VoxelCollision collision(ivec3 v) const {
        if (!world.hasChunk(world::chunkOf(v))) {
            world::VoxelCollision c;
            c.boxes[0] = {vec3(0.0f), vec3(1.0f)};
            c.count = 1;
            return c;
        }
        return world::voxelCollision(world, v);
    }

    void streamChunks(i32 radius);
    void streamChunksInBackground(i32 radius);
    void addStreamedChunk(world::ChunkCoord c, world::ChunkData data, bool fromSave);
    bool wantedByAnyPlayer(world::ChunkCoord c, i32 keep) const;
    void unloadFarChunks(i32 radius);

    // Growth (saplings into trees).
    f32 nextGrowRoll() {
        growRng = mix64(growRng + 0x9E3779B97F4A7C15ull);
        return static_cast<f32>(growRng >> 40) * (1.0f / 16777216.0f);
    }
    void startGrowing(ivec3 v, world::BlockId b) {
        if (b >= growable.size() || !growable[b])
            return;
        std::erase_if(growing, [&](const Growing& g) { return g.voxel == v; });
        growing.push_back({v, b, tick + growTicks(b)});
    }
    // randomTickSpeed 3 is normal speed; 0 stops growth (checked again every minute).
    u32 growTicks(world::BlockId b) {
        const f32 seconds = config->growth->growSeconds(b, nextGrowRoll());
        const i32 speed = config->rules.randomTickSpeed;
        if (speed <= 0)
            return ticksFor(60.0f);
        return std::max(1u, ticksFor(seconds * 3.0f / static_cast<f32>(speed)));
    }
    void scanForGrowing(world::ChunkCoord c);
    // Grass regrowth (see SoilWatch).
    bool openAbove(ivec3 v) const {
        const world::BlockId b = blockAt(v + ivec3(0, 1, 0));
        return b != world::kInvalidBlock && b < registry.size() && !registry.isOpaque(b) &&
               registry.info(b).fluid == world::Fluid::None;
    }
    bool coveredAbove(ivec3 v) const {
        const world::BlockId b = blockAt(v + ivec3(0, 1, 0));
        return b != world::kInvalidBlock && b < registry.size() &&
               (registry.isOpaque(b) || registry.info(b).fluid != world::Fluid::None);
    }
    bool bareDirt(ivec3 v) const { return dirtId != world::kInvalidBlock && blockAt(v) == dirtId && openAbove(v); }
    bool coveredGrass(ivec3 v) const {
        return grassId != world::kInvalidBlock && blockAt(v) == grassId && coveredAbove(v);
    }
    void watchSoil(ivec3 v, bool spreading);
    void noteSoil(ivec3 v);
    void stepSoil(std::vector<net::BlockEdit>& edits);
    void stepGrowth(std::vector<net::BlockEdit>& edits);
    // The world for GrowthRules (kInvalidBlock where no chunk is loaded).
    world::BlockId blockAt(ivec3 v) const {
        return world.hasChunk(world::chunkOf(v)) ? world.getBlock(v) : world::kInvalidBlock;
    }
    // A plant that may no longer stand at `v` (GrowthRules::canStay: a crop
    // whose farmland is gone) breaks and drops what breaking it by hand gives.
    // Goes on up the column: a whole sugar cane pops when its base goes.
    void breakUnsupported(ivec3 v, std::vector<net::BlockEdit>& edits);
    // After `v` changed: the plant on top of it and the plants on top of its
    // four side neighbours (sugar cane beside water that has gone).
    void breakUnsupportedAround(ivec3 v, std::vector<net::BlockEdit>& edits) {
        breakUnsupported(v + ivec3(0, 1, 0), edits);
        for (const ivec3 d : {ivec3(1, 1, 0), ivec3(-1, 1, 0), ivec3(0, 1, 1), ivec3(0, 1, -1)})
            breakUnsupported(v + d, edits);
    }
};

void Sim::Impl::scanForGrowing(world::ChunkCoord c) {
    const world::ChunkData* chunk = world.findChunk(c);
    if (!chunk)
        return;
    if (chunk->isUniform()) {
        if (chunk->get(0u) >= growable.size() || !growable[chunk->get(0u)])
            return;
    }
    static thread_local std::vector<world::BlockId> dense(world::kChunkVolume);
    chunk->copyTo(dense);
    const ivec3 o = c.origin();
    for (u32 i = 0; i < world::kChunkVolume; ++i) {
        const world::BlockId b = dense[i];
        if (b < growable.size() && growable[b])
            startGrowing(o + ivec3(static_cast<i32>(i % world::kChunkSize),
                                   static_cast<i32>(i / (world::kChunkSize * world::kChunkSize)),
                                   static_cast<i32>((i / world::kChunkSize) % world::kChunkSize)),
                         b);
    }
}

void Sim::Impl::breakUnsupported(ivec3 v, std::vector<net::BlockEdit>& edits) {
    for (i32 k = 0; k < world::kChunkSize; ++k, v.y += 1) {
        if (!config->growth || !world.hasChunk(world::chunkOf(v)))
            return;
        const world::BlockId b = world.getBlock(v);
        if (b == world::kAir || config->growth->canStay([this](ivec3 q) { return blockAt(q); }, v, b))
            return;
        world.setBlock(v, world::kAir);
        edits.push_back({v, world::kAir, net::kInvalidPlayer});
        editedChunks.insert(world::chunkOf(v));
        fluids.onBlockChanged(world, v, tick);
        circuits.onBlockChanged(v);
        if (const items::Content* content = config->content.get()) {
            const u64 seed = mix64(config->seed.value ^ mix64(static_cast<u64>(tick) ^
                                                              (static_cast<u64>(static_cast<u32>(v.x)) << 1) ^
                                                              (static_cast<u64>(static_cast<u32>(v.y)) << 22) ^
                                                              (static_cast<u64>(static_cast<u32>(v.z)) << 43)));
            const std::vector<items::ItemStack> drops = items::harvestDrops(*content, b, {}, seed);
            for (usize i = 0; i < drops.size(); ++i)
                spawnDropped(vec3(v) + vec3(0.5f, 0.3f, 0.5f), breakPopVelocity(v, static_cast<u32>(i)), drops[i],
                             kBreakPickupDelaySeconds);
        }
    }
}

// Watches `v` (bare dirt that may turn to grass, or covered grass that turns
// to dirt): spreading waits 10..40 s, covered grass dies in 4..12 s, both
// scaled by randomTickSpeed like growth (0 stops it: checked each minute).
void Sim::Impl::watchSoil(ivec3 v, bool spreading) {
    if (std::any_of(soil.begin(), soil.end(), [&](const SoilWatch& w) { return w.voxel == v; }))
        return;
    soilRng = mix64(soilRng + 0x9E3779B97F4A7C15ull);
    const f32 roll = static_cast<f32>(soilRng >> 40) * (1.0f / 16777216.0f);
    const f32 seconds = spreading ? kGrassSpreadMinSeconds + roll * (kGrassSpreadMaxSeconds - kGrassSpreadMinSeconds)
                                  : kGrassDieMinSeconds + roll * (kGrassDieMaxSeconds - kGrassDieMinSeconds);
    const i32 speed = config->rules.randomTickSpeed;
    const u32 ticks = speed <= 0 ? ticksFor(60.0f) : ticksFor(seconds * 3.0f / static_cast<f32>(speed));
    soil.push_back({v, tick + std::max(1u, ticks)});
}

// After the block at `v` changed: the soil there and just below it (dirt a
// broken grass block left bare, grass a placed block covered), and, when `v`
// is now grass, the bare dirt around it that it can spread to.
void Sim::Impl::noteSoil(ivec3 v) {
    if (dirtId == world::kInvalidBlock || grassId == world::kInvalidBlock)
        return;
    for (const ivec3 q : {v, v - ivec3(0, 1, 0)}) {
        if (bareDirt(q))
            watchSoil(q, true);
        else if (coveredGrass(q))
            watchSoil(q, false);
    }
    if (blockAt(v) != grassId)
        return;
    for (i32 dy = -1; dy <= 1; ++dy)
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx)
                if ((dx | dy | dz) != 0 && bareDirt(v + ivec3(dx, dy, dz)))
                    watchSoil(v + ivec3(dx, dy, dz), true);
}

// Due watches: bare dirt with grass in the 3x3x3 around it becomes grass (no
// grass near: stop watching; grass spreading next to it watches it again),
// covered grass becomes dirt. Anything else changed meanwhile and is dropped.
void Sim::Impl::stepSoil(std::vector<net::BlockEdit>& edits) {
    for (usize i = 0; i < soil.size();) {
        const SoilWatch w = soil[i];
        if (w.due > tick) {
            ++i;
            continue;
        }
        soil[i] = soil.back();
        soil.pop_back();
        world::BlockId to = world::kInvalidBlock;
        if (bareDirt(w.voxel)) {
            bool grassNear = false;
            for (i32 dy = -1; dy <= 1 && !grassNear; ++dy)
                for (i32 dz = -1; dz <= 1 && !grassNear; ++dz)
                    for (i32 dx = -1; dx <= 1 && !grassNear; ++dx)
                        grassNear = (dx | dy | dz) != 0 && blockAt(w.voxel + ivec3(dx, dy, dz)) == grassId &&
                                    openAbove(w.voxel + ivec3(dx, dy, dz));
            if (grassNear)
                to = grassId;
            else
                continue;
        } else if (coveredGrass(w.voxel)) {
            to = dirtId;
        } else {
            continue;
        }
        world.setBlock(w.voxel, to);
        edits.push_back({w.voxel, to, net::kInvalidPlayer});
        editedChunks.insert(world::chunkOf(w.voxel));
    }
}

// Due growing blocks turn into what GrowthRules::grow says (a tree, a crop's
// next stage), as ordinary edits; one that cannot grow yet (no room) waits
// another period. A grown block that grows on (a crop stage) starts a timer.
void Sim::Impl::stepGrowth(std::vector<net::BlockEdit>& edits) {
    const auto at = [this](ivec3 v) { return blockAt(v); };
    std::vector<std::pair<ivec3, world::BlockId>> next;
    for (usize i = 0; i < growing.size();) {
        Growing& g = growing[i];
        if (g.due > tick) {
            ++i;
            continue;
        }
        if (at(g.voxel) != g.block) { // broken or replaced meanwhile
            growing[i] = growing.back();
            growing.pop_back();
            continue;
        }
        grown.clear();
        config->growth->grow(at, g.voxel, g.block, mix64(config->seed.value ^ mix64(growRng ^ tick)), grown);
        if (grown.empty()) {
            g.due = tick + growTicks(g.block);
            ++i;
            continue;
        }
        for (const auto& [v, b] : grown) {
            if (b >= registry.size() || !world.hasChunk(world::chunkOf(v)) || world.getBlock(v) == b)
                continue;
            world.setBlock(v, b);
            edits.push_back({v, b, net::kInvalidPlayer});
            editedChunks.insert(world::chunkOf(v));
            fluids.onBlockChanged(world, v, tick);
            circuits.onBlockChanged(v);
            next.emplace_back(v, b);
        }
        if (at(g.voxel) == g.block) { // grew something beside it and stays (a ripe stem's fruit, sugar cane)
            g.due = tick + std::max(1u, ticksFor(config->growth->growSeconds(g.block, nextGrowRoll())));
            ++i;
            continue;
        }
        growing[i] = growing.back();
        growing.pop_back();
    }
    for (const auto& [v, b] : next)
        startGrowing(v, b);
}

static vec3 eyeOf(const PlayerInfo& p) {
    const world::PlayerShape shape;
    const f32 eyeHeight =
        p.move.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
    return p.move.position + vec3(0.0f, eyeHeight, 0.0f);
}

bool Sim::Impl::stationNear(const PlayerInfo& p, world::BlockId station) const {
    const items::Content& content = *config->content;
    const vec3 eye = eyeOf(p);
    const f32 reach = config->stationReach;
    const ivec3 lo = world::voxelAt(eye - vec3(reach));
    const ivec3 hi = world::voxelAt(eye + vec3(reach));
    for (i32 y = lo.y; y <= hi.y; ++y)
        for (i32 z = lo.z; z <= hi.z; ++z)
            for (i32 x = lo.x; x <= hi.x; ++x) {
                const ivec3 v(x, y, z);
                if (!world.hasChunk(world::chunkOf(v)) || content.familyOf(world.getBlock(v)) != station)
                    continue;
                const vec3 closest = glm::clamp(eye, vec3(v), vec3(v) + vec3(1.0f));
                if (glm::distance(eye, closest) <= reach)
                    return true;
            }
    return false;
}

bool Sim::Impl::applyInventory(PlayerInfo& p, const net::InventoryRequest& req) {
    if (!config->content)
        return false;
    const items::Content& content = *config->content;
    switch (req.op) {
    case net::InventoryOp::None:
        return false;
    case net::InventoryOp::Enchant:
        return enchant(p, req.to);
    case net::InventoryOp::OpenContainer:
        return openContainer(p, req.container);
    case net::InventoryOp::CloseContainer:
        trading.erase(p.id);
        return closeContainer(p);
    case net::InventoryOp::OpenTrade:
        return openTrade(p, req.entity);
    case net::InventoryOp::Trade:
        return tradeWith(p, req.recipe, std::max<u32>(1, req.times));
    case net::InventoryOp::CreativeTake: {
        // The creative palette: any item into any storage slot (armour slots
        // still take only matching armour, through MoveSlot).
        if (p.mode != world::GameMode::Creative || req.to >= items::kInventorySlots)
            return false;
        if (req.item == items::kNoItem) {
            p.inventory.setSlot(req.to, {});
            return true;
        }
        if (!content.items.valid(req.item))
            return false;
        const u16 n = static_cast<u16>(std::clamp<u32>(req.times, 1, content.items.maxStack(req.item)));
        p.inventory.setSlot(req.to, {req.item, n, 0, 0});
        return true;
    }
    case net::InventoryOp::MoveSlot:
        if (req.from >= net::kContainerSlotBase || req.to >= net::kContainerSlotBase)
            return containerMove(p, req.from, req.to, 0);
        return p.inventory.move(content.items, req.from, req.to);
    case net::InventoryOp::MoveCount:
        if (req.from >= net::kContainerSlotBase || req.to >= net::kContainerSlotBase)
            return containerMove(p, req.from, req.to, std::max<u32>(1, req.times));
        return p.inventory.moveCount(content.items, req.from, req.to, req.times);
    case net::InventoryOp::Drop: {
        const std::optional<SlotRef> ref = slotRef(p, req.from);
        if (!ref)
            return false;
        const items::ItemStack held = getSlot(p, *ref);
        if (held.empty())
            return false;
        const u16 n = static_cast<u16>(std::clamp<u32>(req.times, 1, held.count));
        items::ItemStack rest = held;
        rest.count = static_cast<u16>(held.count - n);
        setSlot(p, *ref, rest);
        // Thrown forward from the eye, the way the player looks.
        auto yawIt = yaw.find(p.id);
        const f32 yw = yawIt == yaw.end() ? 0.0f : yawIt->second;
        const f32 cp = std::cos(p.pitch);
        const vec3 fwd(-std::sin(yw) * cp, std::sin(p.pitch), -std::cos(yw) * cp);
        spawnDropped(eyeOf(p) + fwd * 0.4f - vec3(0.0f, 0.3f, 0.0f), fwd * 4.0f + vec3(0.0f, 1.5f, 0.0f),
                     [&] {
                         items::ItemStack thrown = held;
                         thrown.count = n;
                         return thrown;
                     }(),
                     config->dropPickupDelaySeconds);
        return true;
    }
    case net::InventoryOp::Craft: {
        if (req.recipe >= content.recipes.size())
            return false;
        const items::Recipe& recipe = content.recipes.get(req.recipe);
        if (recipe.smelting || recipe.smithing)
            return false; // cooked in a furnace's slots / made at a smithing table, not crafted
        if (recipe.stationBlock != world::kInvalidBlock && !stationNear(p, recipe.stationBlock))
            return false;
        u32 made = 0;
        const u32 times = std::clamp<u32>(req.times, 1, 64);
        while (made < times && p.inventory.craft(content.items, recipe))
            ++made;
        if (made > 0)
            tracker->crafted(p, recipe.output.item, made * recipe.output.count);
        return made > 0;
    }
    }
    return false;
}

bool Sim::Impl::withinReach(const PlayerInfo& p, ivec3 voxel, f32 reach) const {
    const vec3 eye = eyeOf(p);
    const vec3 closest = glm::clamp(eye, vec3(voxel), vec3(voxel) + vec3(1.0f));
    return glm::distance(eye, closest) <= reach;
}

bool Sim::Impl::openContainer(PlayerInfo& p, ivec3 voxel) {
    const items::Content& content = *config->content;
    if (!world.hasChunk(world::chunkOf(voxel)) || !withinReach(p, voxel, config->maxReach))
        return false;
    const world::BlockId b = world.getBlock(voxel);
    const bool station = content.isEnchantingTable(b) || content.isAnvil(b) || content.isGrindstone(b) ||
                         content.isSmithingTable(b);
    if (!content.isFurnace(b) && !content.isStorage(b) && !station && !content.isBrewingStand(b))
        return false;
    const bool changed = closeContainer(p);
    if (content.isBrewingStand(b))
        brewing.try_emplace(voxel);
    else if (content.isFurnace(b))
        furnaces.try_emplace(voxel);
    else if (content.isStorage(b))
        for (const ivec3& half : storageHalves(voxel))
            chests.try_emplace(half);
    trading.erase(p.id);
    p.containerOpen = true;
    p.container = voxel;
    return changed; // only when a previous station gave items back
}

bool Sim::Impl::closeContainer(PlayerInfo& p) {
    const bool hadItems = std::any_of(p.station.begin(), p.station.end(), [](const items::ItemStack& s) { return !s.empty(); });
    returnStation(p);
    p.containerOpen = false;
    return hadItems;
}

// Enchanting table offer `index`: needs the offer's level and index + 1
// levels and azurite; the item and seed change.
bool Sim::Impl::enchant(PlayerInfo& p, u32 index) {
    if (stationKind(p) != net::ContainerKind::EnchantingTable || index >= items::kEnchantOffers)
        return false;
    const items::Content& c = *config->content;
    items::ItemStack& item = p.station[items::kEnchantItemSlot];
    items::ItemStack& fuel = p.station[items::kEnchantFuelSlot];
    const u32 shelves = bookshelvesAround(p.container);
    const auto offers = items::enchantOffers(c, item, shelves, p.enchantSeed);
    const items::EnchantOffer& o = offers[index];
    const u32 level = items::xpLevelOf(p.xp).level;
    if (o.cost == 0 || level < o.cost || fuel.item != c.enchantFuel || fuel.count < index + 1)
        return false;
    const std::optional<u32> left = items::spendLevels(p.xp, index + 1);
    if (!left)
        return false;
    item = items::applyEnchantOffer(c, item, shelves, p.enchantSeed, index);
    fuel.count = static_cast<u16>(fuel.count - (index + 1));
    if (fuel.count == 0)
        fuel = {};
    p.xp = *left;
    p.stats.add("enchanted");
    p.enchantSeed = static_cast<u32>(nextXpRoll());
    return false; // the station changed, not the inventory (containerUpdates sends it)
}

// Taking a station's output: spends the inputs (and the anvil's levels).
bool Sim::Impl::takeStationOutput(PlayerInfo& p, SlotRef dst) {
    const net::ContainerKind kind = stationKind(p);
    const items::StationResult r = stationResult(p, kind);
    if (r.output.empty() || r.tooExpensive || dst.output || dst.station || dst.furnace)
        return false;
    if (!getSlot(p, dst).empty())
        return false;
    if (kind == net::ContainerKind::Anvil) {
        const std::optional<u32> left = items::spendLevels(p.xp, r.levelCost);
        if (!left)
            return false;
        p.xp = *left;
    }
    items::ItemStack& a = p.station[items::kStationLeft];
    items::ItemStack& b = p.station[items::kStationRight];
    if (kind == net::ContainerKind::Grindstone && a.empty()) {
        b = {}; // the one item was in the bottom slot
    } else {
        a = {};
        b.count = static_cast<u16>(b.count - std::min(b.count, r.rightUsed));
        if (b.count == 0)
            b = {};
    }
    setSlot(p, dst, r.output);
    if (r.xpReturned > 0)
        dropXp(vec3(p.container) + vec3(0.5f, 1.1f, 0.5f), r.xpReturned);
    p.enchantSeed = static_cast<u32>(nextXpRoll()); // a new grindstone roll next time
    return true;
}

std::optional<Sim::Impl::SlotRef> Sim::Impl::slotRef(PlayerInfo& p, u32 slot) {
    if (slot < items::kInventorySlots)
        return SlotRef{nullptr, nullptr, nullptr, slot, false};
    if (slot < net::kContainerSlotBase || !p.containerOpen)
        return std::nullopt;
    const u32 index = slot - net::kContainerSlotBase;
    if (auto st = brewing.find(p.container); st != brewing.end()) {
        if (index >= items::kBrewSlots)
            return std::nullopt;
        return SlotRef{nullptr, nullptr, nullptr, index, false, &st->second};
    }
    if (const net::ContainerKind kind = stationKind(p); kind != net::ContainerKind::None) {
        if (index >= stationSlots(kind))
            return std::nullopt;
        if (index == items::kStationOutput)
            return SlotRef{nullptr, nullptr, nullptr, index, true};
        return SlotRef{nullptr, &p.station[index], nullptr, index, false};
    }
    if (isStorageAt(p.container)) {
        const std::vector<ivec3> halves = storageHalves(p.container);
        const u32 half = index / kChestSlots;
        if (half >= halves.size() || index % kChestSlots >= storageSlots(halves[half]))
            return std::nullopt;
        return SlotRef{nullptr, nullptr, &chests[halves[half]], index % kChestSlots, false};
    }
    auto it = furnaces.find(p.container);
    if (it == furnaces.end() || index >= items::kFurnaceSlots)
        return std::nullopt;
    return SlotRef{&it->second, nullptr, nullptr, index, false};
}

// Moves between the inventory and the open container (or within it): the
// whole stack (count 0: merge, else swap) or up to `count` items onto an
// empty or matching slot. Furnace slots only take what they accept.
bool Sim::Impl::containerMove(PlayerInfo& p, u32 from, u32 to, u32 count) {
    const std::optional<SlotRef> a = slotRef(p, from), b = slotRef(p, to);
    if (!a || !b || from == to)
        return false;
    if (a->output)
        return takeStationOutput(p, *b);
    items::ItemStack src = getSlot(p, *a), dst = getSlot(p, *b);
    if (src.empty())
        return false;
    const bool same = !dst.empty() && dst.item == src.item && src.instance == 0 && dst.instance == 0 &&
                      src.enchants == dst.enchants && src.repairCost == dst.repairCost && config->content->items.maxStack(src.item) > 1;
    // Taking from a furnace's output gives its smelting XP.
    const bool smelted = a->furnace && a->index == items::kFurnaceOutput && !b->furnace;
    const u16 srcBefore = src.count;
    if (count > 0 || same || slotMax(p, *b, src.item) < src.count) {
        if (!dst.empty() && !same)
            return false;
        if (!accepts(p, *b, src))
            return false;
        const u32 max = slotMax(p, *b, src.item);
        const u32 room = max - std::min<u32>(max, dst.empty() ? 0u : dst.count);
        const u32 n = std::min<u32>({count > 0 ? count : src.count, src.count, room});
        if (n == 0)
            return false;
        if (dst.empty()) {
            dst = src;
            dst.count = 0;
        }
        dst.count = static_cast<u16>(dst.count + n);
        src.count = static_cast<u16>(src.count - n);
        setSlot(p, *b, dst);
        setSlot(p, *a, src);
        if (smelted) {
            items::ItemStack taken = dst;
            taken.count = static_cast<u16>(n);
            smeltXp(p, taken);
        }
        return true;
    }
    if (!accepts(p, *b, src) || !accepts(p, *a, dst))
        return false;
    if (!dst.empty() && slotMax(p, *a, dst.item) < dst.count)
        return false;
    setSlot(p, *b, src);
    setSlot(p, *a, dst);
    if (smelted) {
        items::ItemStack taken = src;
        taken.count = srcBefore;
        smeltXp(p, taken);
    }
    return true;
}

// A broken brewing stand spills what it held.
void Sim::Impl::dropBrewing(ivec3 voxel) {
    auto it = brewing.find(voxel);
    if (it == brewing.end())
        return;
    for (const items::ItemStack& st : it->second.slots)
        if (!st.empty())
            spawnDropped(vec3(voxel) + vec3(0.5f, 0.3f, 0.5f), breakPopVelocity(voxel), st, kBreakPickupDelaySeconds);
    brewing.erase(it);
    brewer.erase(voxel);
}

void Sim::Impl::tickBrewing(f32 dt) {
    if (!config->content)
        return;
    const items::Content& content = *config->content;
    for (auto it = brewing.begin(); it != brewing.end();) {
        const ivec3 v = it->first;
        if (world.hasChunk(world::chunkOf(v)) && !content.isBrewingStand(world.getBlock(v))) {
            ++it;
            dropBrewing(v);
            it = brewing.begin();
            continue;
        }
        for (const PlayerInfo& p : players)
            if (p.containerOpen && p.container == v)
                brewer[v] = p.id;
        const auto bottles = [](const items::BrewingState& b) {
            return std::array<items::ItemStack, 3>{b.slots[0], b.slots[1], b.slots[2]};
        };
        const std::array<items::ItemStack, 3> before = bottles(it->second);
        // A finished brew changes the bottles (starting one only spends fuel).
        if (items::stepBrewing(content, it->second, dt, config->brewSeconds) && bottles(it->second) != before)
            if (const auto who = brewer.find(v); who != brewer.end())
                if (PlayerInfo* p = findPlayer(who->second))
                    p->stats.add("brewed");
        const bool idle = it->second.empty() && it->second.fuel == 0;
        const bool open = std::any_of(players.begin(), players.end(),
                                      [&](const PlayerInfo& p) { return p.containerOpen && p.container == v; });
        if (idle && !open) {
            brewer.erase(v);
            it = brewing.erase(it);
        }
        else
            ++it;
    }
}

// A broken furnace spills what it held.
void Sim::Impl::dropFurnace(ivec3 voxel) {
    auto it = furnaces.find(voxel);
    if (it == furnaces.end())
        return;
    for (const items::ItemStack& st : it->second.slots)
        if (!st.empty())
            spawnDropped(vec3(voxel) + vec3(0.5f, 0.3f, 0.5f), breakPopVelocity(voxel), st, kBreakPickupDelaySeconds);
    furnaces.erase(it);
}

void Sim::Impl::tickMap() {
    DC_PROFILE_ZONE();
    const items::Content* content = config->content.get();
    if (!content || content->mapItem == items::kNoItem || config->mapRadius < 1.0f)
        return;
    const i32 radius = static_cast<i32>(config->mapRadius);
    const i32 rows = 2 * radius + 1;
    const f32 sweepTicks = std::max(1.0f, static_cast<f32>(ticksFor(config->mapSweepSeconds)));
    const i32 rowsPerTick = std::max(1, static_cast<i32>(std::ceil(static_cast<f32>(rows) / sweepTicks)));
    for (const PlayerInfo& p : players) {
        if (p.inventory.count(content->mapItem) == 0)
            continue;
        const ivec3 at = world::voxelAt(p.move.position);
        // Look down from a little above the player's head room. A column whose
        // top scanned voxel is already solid is buried (the player is deep
        // underground): it keeps what the map knew.
        const i32 topY = at.y + kMapLookUp;
        const i32 bottomY = at.y - kMapLookDown;
        i32& row = mapRow[p.id];
        for (i32 n = 0; n < rowsPerTick; ++n, row = (row + 1) % rows) {
            const i32 z = at.z - radius + row;
            for (i32 x = at.x - radius; x <= at.x + radius; ++x) {
                const i32 dx = x - at.x, dz = z - at.z;
                if (dx * dx + dz * dz > radius * radius)
                    continue;
                const std::optional<world::MapColumn> top = world::surveyColumn(world, x, z, topY, bottomY);
                if (!top || top->height >= topY)
                    continue;
                map.set(x, z, *top);
            }
        }
    }
}

// A broken chest or barrel spills what it held (only its own half of a double chest).
void Sim::Impl::dropChest(ivec3 voxel) {
    auto it = chests.find(voxel);
    if (it == chests.end())
        return;
    u32 n = 0;
    for (const items::ItemStack& st : it->second)
        if (!st.empty())
            spawnDropped(vec3(voxel) + vec3(0.5f, 0.3f, 0.5f), breakPopVelocity(voxel, n++), st, kBreakPickupDelaySeconds);
    chests.erase(it);
}

// Forgets empty chests nobody has open, and spills any whose block is gone.
void Sim::Impl::sweepChests() {
    std::vector<ivec3> spill, forget;
    for (const auto& [v, slots] : chests) {
        if (world.hasChunk(world::chunkOf(v)) && !isStorageAt(v)) {
            spill.push_back(v);
            continue;
        }
        if (!chestEmpty(slots))
            continue;
        const bool open = std::any_of(players.begin(), players.end(), [&](const PlayerInfo& p) {
            if (!p.containerOpen)
                return false;
            const std::vector<ivec3> halves = storageHalves(p.container);
            return std::find(halves.begin(), halves.end(), v) != halves.end();
        });
        if (!open)
            forget.push_back(v);
    }
    for (const ivec3& v : spill)
        dropChest(v);
    for (const ivec3& v : forget)
        chests.erase(v);
}

// ---- Circuits and hoppers (docs/circuits.md) ----------------------------------

namespace {

constexpr u32 kHopperIntervalTicks = 8; // one item in and one out every 8 ticks (3.75 a second)

bool sameKind(const items::ItemStack& a, const items::ItemStack& b) {
    return a.item == b.item && a.instance == 0 && b.instance == 0 && a.wear == b.wear && a.enchants == b.enchants &&
           a.repairCost == b.repairCost;
}

// Puts one of `one` (count 1) into the first slot of `slots` that takes it.
template <class Slots> bool insertOne(const items::Content& content, Slots& slots, u32 count, const items::ItemStack& one) {
    const u16 max = std::max<u16>(1, content.items.maxStack(one.item));
    for (u32 i = 0; i < count; ++i)
        if (!slots[i].empty() && sameKind(slots[i], one) && slots[i].count < max) {
            ++slots[i].count;
            return true;
        }
    for (u32 i = 0; i < count; ++i)
        if (slots[i].empty()) {
            slots[i] = one;
            slots[i].count = 1;
            return true;
        }
    return false;
}

} // namespace

// Containers, signs, beds, spawners and other blocks that hold more than their id stay put.
bool Sim::Impl::circuitImmovable(ivec3 v, world::BlockId b) const {
    if (chests.contains(v) || furnaces.contains(v) || brewing.contains(v) || campfires.contains(v))
        return true;
    const world::BlockInfo& info = registry.info(b);
    if (world::isSign(info) || info.name.starts_with("spawner_"))
        return true;
    if (const items::Content* c = config->content.get())
        return c->isStorage(b) || c->isFurnace(b) || c->isBrewingStand(b) || c->isCampfire(b) || c->isBed(b) ||
               c->isEnchantingTable(b) || c->isAnvil(b) || c->isGrindstone(b) || c->isSmithingTable(b);
    return false;
}

// A block crushed by a piston or left without its floor breaks and drops its item.
void Sim::Impl::circuitBreak(ivec3 v, world::BlockId b, std::vector<net::BlockEdit>& edits) {
    const world::BlockId remains =
        registry.info(b).fluid == world::Fluid::Water && fluidIds.valid() ? fluidIds.water.source : world::kAir;
    world.setBlock(v, remains);
    edits.push_back({v, remains, net::kInvalidPlayer});
    editedChunks.insert(world::chunkOf(v));
    fluids.onBlockChanged(world, v, tick);
    circuits.onBlockChanged(v);
    if (doors.isDoor(b)) { // the other half goes too
        const ivec3 other = v + ivec3(0, doors.partnerDy(b), 0);
        if (world.hasChunk(world::chunkOf(other)) && world.getBlock(other) == doors.partner(b)) {
            world.setBlock(other, world::kAir);
            edits.push_back({other, world::kAir, net::kInvalidPlayer});
            editedChunks.insert(world::chunkOf(other));
            circuits.onBlockChanged(other);
        }
    }
    if (const items::Content* content = config->content.get(); content && config->rules.doTileDrops) {
        const u64 seed = mix64(config->seed.value ^ mix64(static_cast<u64>(tick) ^ 0xC12Cull ^
                                                          (static_cast<u64>(static_cast<u32>(v.x)) << 1) ^
                                                          (static_cast<u64>(static_cast<u32>(v.y)) << 22) ^
                                                          (static_cast<u64>(static_cast<u32>(v.z)) << 43)));
        const std::vector<items::ItemStack> drops = items::harvestDrops(*content, b, {}, seed);
        for (usize i = 0; i < drops.size(); ++i)
            spawnDropped(vec3(v) + vec3(0.5f, 0.3f, 0.5f), breakPopVelocity(v, static_cast<u32>(i)), drops[i],
                         kBreakPickupDelaySeconds);
    }
}

// Power opens or closes a whole door.
void Sim::Impl::circuitDoor(ivec3 bottom, bool open, std::vector<net::BlockEdit>& edits) {
    if (!world.hasChunk(world::chunkOf(bottom)))
        return;
    const world::BlockId b = world.getBlock(bottom);
    const std::optional<world::DoorPart> part = doors.part(b);
    if (!part || part->top || part->open == open)
        return;
    const world::BlockId now = doors.variant(part->door, part->facing, false, open);
    world.setBlock(bottom, now);
    edits.push_back({bottom, now, net::kInvalidPlayer});
    editedChunks.insert(world::chunkOf(bottom));
    const ivec3 above = bottom + ivec3(0, 1, 0);
    if (world.hasChunk(world::chunkOf(above)) && world.getBlock(above) == doors.partner(b)) {
        const world::BlockId top = doors.partner(now);
        world.setBlock(above, top);
        edits.push_back({above, top, net::kInvalidPlayer});
        editedChunks.insert(world::chunkOf(above));
    }
}

// Players in the cells a piston just filled ride along one block.
void Sim::Impl::circuitPush(std::span<const ivec3> cells, ivec3 dir) {
    for (PlayerInfo& p : players) {
        if (p.mode == world::GameMode::Spectator)
            continue;
        const world::Aabb box = world::playerBounds(p.move);
        const bool hit = std::any_of(cells.begin(), cells.end(), [&](ivec3 c) { return world::overlapsVoxel(box, c); });
        if (!hit)
            continue;
        p.move.position += vec3(dir);
        if (dir.y > 0) {
            p.move.velocity.y = std::max(p.move.velocity.y, 0.0f);
            p.move.onGround = true;
            fallPeak.erase(p.id);
        }
    }
}

void Sim::Impl::stepCircuits(std::vector<net::BlockEdit>& edits) {
    if (!circuits.enabled())
        return;
    circuitBodies.clear();
    if (circuits.wantsBodies()) {
        for (const PlayerInfo& p : players)
            if (p.mode != world::GameMode::Spectator)
                circuitBodies.push_back(world::playerBounds(p.move));
        creatureScratch.clear();
        creatureSystem->appendStates(creatureScratch);
        for (const net::EntityState& e : creatureScratch)
            circuitBodies.push_back({e.position - vec3(0.3f, 0.0f, 0.3f), e.position + vec3(0.3f, 0.9f, 0.3f)});
        for (const Dropped& d : dropped)
            circuitBodies.push_back(
                {d.item.position - vec3(0.125f, 0.0f, 0.125f), d.item.position + vec3(0.125f, 0.25f, 0.125f)});
    }
    CircuitHooks hooks;
    hooks.immovable = [this](ivec3 v, world::BlockId b) { return circuitImmovable(v, b); };
    hooks.breakBlock = [this, &edits](ivec3 v, world::BlockId b) { circuitBreak(v, b, edits); };
    hooks.setDoor = [this, &edits](ivec3 v, bool open) { circuitDoor(v, open, edits); };
    hooks.pushBodies = [this](std::span<const ivec3> cells, ivec3 dir) { circuitPush(cells, dir); };
    const usize first = edits.size();
    circuits.step(world, tick, circuitBodies, hooks, edits);
    for (usize i = first; i < edits.size(); ++i) {
        editedChunks.insert(world::chunkOf(edits[i].voxel));
        fluids.onBlockChanged(world, edits[i].voxel, tick);
    }
}

bool Sim::Impl::hopperGive(ChestSlots& from, u32 fromCount, ivec3 to, bool fromAbove) {
    const items::Content& content = *config->content;
    if (!world.hasChunk(world::chunkOf(to)))
        return false;
    const world::BlockId tb = world.getBlock(to);
    for (u32 i = 0; i < fromCount; ++i) {
        if (from[i].empty())
            continue;
        items::ItemStack one = from[i];
        one.count = 1;
        bool moved = false;
        if (content.isStorage(tb)) {
            ChestSlots& target = chests[to];
            moved = insertOne(content, target, storageSlots(to), one);
        } else if (content.isFurnace(tb)) {
            items::FurnaceState& f = furnaces[to];
            const u32 slot = fromAbove ? items::kFurnaceInput : items::kFurnaceFuel;
            if (items::furnaceAccepts(content, slot, one)) {
                std::array<items::ItemStack, 1> single{f.slots[slot]};
                moved = insertOne(content, single, 1, one);
                if (moved)
                    f.slots[slot] = single[0];
            }
        } else {
            return false;
        }
        if (moved) {
            if (--from[i].count == 0)
                from[i] = {};
            return true;
        }
    }
    return false;
}

bool Sim::Impl::hopperTake(ivec3 v, ChestSlots& into) {
    const items::Content& content = *config->content;
    const ivec3 above = v + ivec3(0, 1, 0);
    if (!world.hasChunk(world::chunkOf(above)))
        return false;
    const world::BlockId ab = world.getBlock(above);
    if (content.isStorage(ab)) {
        auto it = chests.find(above);
        if (it == chests.end())
            return false;
        return hopperGive(it->second, storageSlots(above), v, true);
    }
    if (content.isFurnace(ab)) {
        auto it = furnaces.find(above);
        if (it == furnaces.end() || it->second.slots[items::kFurnaceOutput].empty())
            return false;
        items::ItemStack& out = it->second.slots[items::kFurnaceOutput];
        items::ItemStack one = out;
        one.count = 1;
        if (!insertOne(content, into, world::kHopperSlots, one))
            return false;
        if (--out.count == 0)
            out = {};
        return true;
    }
    if (registry.isSolid(ab))
        return false;
    // Items lying in the bowl or on top of it fall in, a whole stack at a time.
    const vec3 lo = vec3(v), hi = vec3(v) + vec3(1.0f, 2.0f, 1.0f);
    for (auto it = dropped.begin(); it != dropped.end(); ++it) {
        const vec3 q = it->item.position;
        if (q.x < lo.x || q.y < lo.y + 0.5f || q.z < lo.z || q.x >= hi.x || q.y >= hi.y || q.z >= hi.z || it->pickableAt > tick)
            continue;
        items::ItemStack& st = it->item.stack;
        bool any = false;
        while (st.count > 0) {
            items::ItemStack one = st;
            one.count = 1;
            if (!insertOne(content, into, world::kHopperSlots, one))
                break;
            --st.count;
            any = true;
        }
        if (st.count == 0) {
            pendingDespawn.push_back(it->item.entity);
            dropped.erase(it);
        }
        return any;
    }
    return false;
}

void Sim::Impl::stepHoppers() {
    if (!config->content || !circuits.enabled() || tick % kHopperIntervalTicks != 0)
        return;
    const std::vector<ivec3> all(circuits.hoppers().begin(), circuits.hoppers().end());
    for (const ivec3& v : all) {
        if (circuits.hopperLocked(v) || !hopperAt(v))
            continue;
        const world::CircuitPart& hp = circuits.table().part(world.getBlock(v));
        ChestSlots& mine = chests[v];
        hopperGive(mine, world::kHopperSlots, v + world::pointOffset(hp.facing, hp.pitch), hp.pitch < 0);
        hopperTake(v, chests[v]);
    }
}

void Sim::Impl::tickFurnaces(f32 dt) {
    if (!config->content)
        return;
    const items::Content& content = *config->content;
    for (auto it = furnaces.begin(); it != furnaces.end();) {
        const ivec3 v = it->first;
        if (world.hasChunk(world::chunkOf(v)) && !content.isFurnace(world.getBlock(v))) {
            ++it;
            dropFurnace(v); // the block is gone (should not happen: breaking drops it)
            it = furnaces.begin();
            continue;
        }
        items::stepFurnace(content, it->second, dt, config->smeltSeconds);
        const bool idle = it->second.empty() && !it->second.burning();
        const bool open = std::any_of(players.begin(), players.end(),
                                      [&](const PlayerInfo& p) { return p.containerOpen && p.container == v; });
        if (idle && !open)
            it = furnaces.erase(it); // nothing to remember
        else
            ++it;
    }
}

// ---- Hunger and eating -------------------------------------------------------

void Sim::Impl::movementExhaustion(PlayerInfo& p, const world::MoveState& before, const world::MoveInput& in) {
    if (!hungerOn())
        return;
    const vec3 d = p.move.position - before.position;
    const f32 flat = glm::length(vec2(d.x, d.z));
    if (flat > 2.0f)
        return; // a respawn or teleport, not a walk
    const world::Immersion imm = world::playerImmersion(p.move, [this](ivec3 v) { return fluid(v); });
    if (imm.waist)
        exhaust(p, items::kExhaustSwimPerMetre * glm::length(d));
    else if (in.sprint && in.move != vec2(0.0f))
        exhaust(p, items::kExhaustSprintPerMetre * flat);
    if (in.jump && before.onGround && !p.move.onGround && p.move.velocity.y > 0.0f && !imm.waist)
        exhaust(p, in.sprint ? items::kExhaustSprintJump : items::kExhaustJump);
}

void Sim::Impl::trackFall(PlayerInfo& p, const world::MoveState& before) {
    if (p.mode != world::GameMode::Survival) {
        fallPeak.erase(p.id); // flying or noclip: back in survival, the next landing starts fresh
        return;
    }
    const auto it = fallPeak.find(p.id);
    const f32 y = p.move.position.y;
    if (p.move.onGround) {
        if (it != fallPeak.end() && !before.onGround) {
            const f32 metres = it->second - y;
            fallPeak[p.id] = y;
            const u32 deaths = p.deaths;
            if (const u16 dmg = fallDamageFor(metres); dmg > 0) {
                damagePlayer(p, dmg, creatures::DamageCause::Fall);
                if (p.deaths != deaths)
                    return; // respawned: damagePlayer forgot the fall
            }
        }
        fallPeak[p.id] = y;
        return;
    }
    if (it == fallPeak.end())
        return;
    const world::Immersion imm = world::playerImmersion(p.move, [this](ivec3 v) { return fluid(v); });
    if (imm.feet || p.move.onLadder || p.move.slowFalling)
        it->second = y; // water, ladders and slow falling break a fall
    else
        it->second = std::max(it->second, y);
}

void Sim::Impl::trackSafeSpot(const PlayerInfo& p) {
    if (!p.move.onGround || !world::touchesWorld(p.mode))
        return;
    const world::Immersion imm = world::playerImmersion(p.move, [this](ivec3 v) { return fluid(v); });
    if (imm.fluid == world::Fluid::Lava)
        return;
    lastSafe[p.id] = p.move.position;
}

void Sim::Impl::giveOrDrop(PlayerInfo& p, items::ItemStack st) {
    if (st.empty() || !config->content)
        return;
    const u32 left = p.inventory.add(config->content->items, st);
    markInventory(p.id);
    if (left > 0) {
        st.count = static_cast<u16>(left);
        spawnDropped(p.move.position + vec3(0.0f, 1.2f, 0.0f), vec3(0.0f, 2.0f, 0.0f), st, 0.0f);
    }
}

// Holding use with food eats it after its eat time (and the next one after
// that while use stays held). Letting go, or switching items, starts over.
void Sim::Impl::stepEating(PlayerInfo& p, bool use, f32 dt) {
    const items::Content* content = config->content.get();
    const items::ItemStack held = content ? p.inventory.slot(p.selectedSlot) : items::ItemStack{};
    const items::ItemDesc* d = !held.empty() && content->items.valid(held.item) ? &content->items.info(held.item) : nullptr;
    if (!use || !hungerOn() || !d || !items::canEat(p.hunger, d->food)) {
        p.eatSeconds = 0.0f;
        eatingItem.erase(p.id);
        return;
    }
    items::ItemId& eating = eatingItem[p.id];
    if (eating != held.item) {
        eating = held.item;
        p.eatSeconds = 0.0f;
    }
    p.eatSeconds += dt;
    if (p.eatSeconds + dt * 0.5f < d->food.eatSeconds)
        return;
    p.eatSeconds = 0.0f;
    items::eat(p.hunger, d->food);
    p.stats.add(std::string("eaten.") + d->name);
    alchemy->applyItemEffects(p, *d); // e.g. raw chicken's hunger, the gilded apple's regeneration
    p.inventory.takeOne(p.selectedSlot);
    markInventory(p.id);
    if (d->food.leftover != items::kNoItem) {
        const items::ItemStack bowl{d->food.leftover, 1, 0, 0};
        if (p.inventory.slot(p.selectedSlot).empty())
            p.inventory.setSlot(p.selectedSlot, bowl); // the empty bowl stays in hand
        else
            giveOrDrop(p, bowl);
    }
}

void Sim::Impl::tickHunger(PlayerInfo& p, f32 dt) {
    if (!hungerOn()) {
        p.hunger = items::HungerState{};
        return;
    }
    // Difficulty sets how far starvation goes; naturalRegeneration switches food healing.
    items::HungerRules rules = config->hungerRules;
    rules.starveFloor = world::starvationFloor(config->difficulty);
    if (!config->rules.naturalRegeneration)
        rules.healMinFood = 255; // no slow heal; any fast heal is dropped below
    const items::HungerStep step = items::stepHunger(p.hunger, p.health, p.maxHealth, dt, rules);
    if (step.heal > 0 && config->rules.naturalRegeneration)
        p.health = static_cast<u16>(std::min<u32>(p.maxHealth, u32{p.health} + step.heal));
    if (step.starve > 0)
        damagePlayer(p, step.starve, creatures::DamageCause::Generic);
}

// ---- Campfires --------------------------------------------------------------

bool Sim::Impl::useCampfire(PlayerInfo& p, const net::EditRequest& e) {
    const items::Content& content = *config->content;
    const items::ItemStack held = p.inventory.slot(p.selectedSlot);
    if (held.empty() || items::campfireRecipeFor(content, held.item) == items::kNoRecipe)
        return false;
    items::CampfireState& fire = campfires[e.target];
    if (!items::addToCampfire(content, fire, held.item)) {
        if (fire.empty())
            campfires.erase(e.target);
        return false;
    }
    p.inventory.takeOne(p.selectedSlot);
    markInventory(p.id);
    return true;
}

void Sim::Impl::dropCampfire(ivec3 voxel) {
    auto it = campfires.find(voxel);
    if (it == campfires.end())
        return;
    u32 n = 0;
    for (items::ItemId item : it->second.spots)
        if (item != items::kNoItem)
            spawnDropped(vec3(voxel) + vec3(0.5f, 0.3f, 0.5f), breakPopVelocity(voxel, n++), {item, 1, 0, 0},
                         kBreakPickupDelaySeconds);
    campfires.erase(it);
}

void Sim::Impl::tickCampfires(f32 dt) {
    if (!config->content)
        return;
    const items::Content& content = *config->content;
    std::vector<items::ItemStack> done;
    for (auto it = campfires.begin(); it != campfires.end();) {
        const ivec3 v = it->first;
        if (world.hasChunk(world::chunkOf(v)) && !content.isCampfire(world.getBlock(v))) {
            ++it;
            dropCampfire(v); // the block is gone (breaking drops it first; this is a fallback)
            it = campfires.begin();
            continue;
        }
        done.clear();
        items::stepCampfire(content, it->second, dt, config->campfireCookSeconds, done);
        // Cooked food hops off the fire, like a block drop.
        for (usize i = 0; i < done.size(); ++i)
            spawnDropped(vec3(v) + vec3(0.5f, 0.6f, 0.5f), breakPopVelocity(v, static_cast<u32>(i)), done[i],
                         kBreakPickupDelaySeconds);
        if (it->second.empty())
            it = campfires.erase(it);
        else
            ++it;
    }
    // Standing in a campfire burns, a point a second (fire protection helps).
    for (PlayerInfo& p : players) {
        const ivec3 feet = world::voxelAt(p.move.position + vec3(0.0f, 0.1f, 0.0f));
        const bool inFire = world.hasChunk(world::chunkOf(feet)) && content.isCampfire(world.getBlock(feet));
        f32& t = fireSeconds[p.id];
        if (!inFire) {
            t = 0.0f;
            continue;
        }
        if (t <= 0.0f)
            damagePlayer(p, 1, creatures::DamageCause::Fire);
        t += dt;
        if (t >= 1.0f)
            t = 0.0f;
    }
}

// Closes containers out of reach or broken, then sends each player their
// open container when anything about it changed.
void Sim::Impl::containerUpdates(std::vector<net::ContainerSnapshot>& out) {
    for (PlayerInfo& p : players) {
        const net::ContainerKind station = stationKind(p);
        const bool isStand = p.containerOpen && brewing.contains(p.container);
        const bool storage =
            p.containerOpen && station == net::ContainerKind::None && !isStand && isStorageAt(p.container);
        if (p.containerOpen &&
            ((station == net::ContainerKind::None && !storage && !isStand && !furnaces.contains(p.container)) ||
             !withinReach(p, p.container, config->maxReach + 1.0f)))
            closeContainer(p);
        net::ContainerSnapshot snap;
        snap.player = p.id;
        if (auto t = trading.find(p.id); t != trading.end()) {
            const std::optional<VillagerView> v = villager(t->second);
            auto tr = traders.find(t->second);
            if (!v || tr == traders.end() || !canTradeWith(p, *v)) {
                trading.erase(t);
            } else {
                const items::TraderState& trader = tr->second;
                snap.kind = net::ContainerKind::Trader;
                snap.entity = t->second;
                snap.profession = trader.profession;
                const auto wire = [](const items::ItemStack& st) {
                    return slotStateOf(st); // enchantments too (enchanted books)
                };
                const items::Profession& prof = config->content->professions[trader.profession];
                for (usize i = 0; i < prof.offers.size(); ++i) {
                    const items::TradeOffer& o = prof.offers[i];
                    snap.offers.push_back({wire(o.cost), wire(o.cost2), wire(o.result),
                                           i < trader.uses.size() ? trader.uses[i] : u8{0}, o.maxUses});
                }
            }
        }
        if (snap.kind == net::ContainerKind::None && p.containerOpen && station != net::ContainerKind::None) {
            snap.kind = station;
            snap.voxel = p.container;
            const u32 n = stationSlots(station);
            for (u32 i = 0; i < n && i < items::kStationOutput; ++i)
                snap.slots.push_back(slotStateOf(p.station[i]));
            if (station == net::ContainerKind::EnchantingTable) {
                const auto offers = items::enchantOffers(*config->content, p.station[items::kEnchantItemSlot],
                                                         bookshelvesAround(p.container), p.enchantSeed);
                for (u32 i = 0; i < items::kEnchantOffers; ++i)
                    snap.enchantOffers[i] = {offers[i].cost, offers[i].hint.id, offers[i].hint.level};
            } else {
                const items::StationResult r = stationResult(p, station);
                snap.slots.push_back(slotStateOf(r.output));
                snap.levelCost = r.tooExpensive ? u8{255} : static_cast<u8>(std::min<u32>(r.levelCost, 254));
            }
        } else if (p.containerOpen && isStand && snap.kind == net::ContainerKind::None) {
            const items::BrewingState& b = brewing.at(p.container);
            snap.kind = net::ContainerKind::BrewingStand;
            snap.voxel = p.container;
            for (const items::ItemStack& st : b.slots)
                snap.slots.push_back(slotStateOf(st));
            snap.burn = gauge(static_cast<f32>(b.fuel), static_cast<f32>(std::max<u16>(1, config->content->brewsPerFuel)));
            snap.cook = b.active() ? gauge(b.brewSeconds, config->brewSeconds) : 0;
        } else if (p.containerOpen && storage && snap.kind == net::ContainerKind::None) {
            snap.kind = net::ContainerKind::Chest;
            snap.voxel = p.container;
            for (const ivec3& half : storageHalves(p.container)) {
                const ChestSlots& slots = chests[half]; // made on open; a new partner chest starts empty
                const u32 n = storageSlots(half);      // a hopper shows its 5
                for (u32 i = 0; i < n; ++i)
                    snap.slots.push_back(slotStateOf(slots[i]));
            }
        } else if (p.containerOpen && snap.kind == net::ContainerKind::None) {
            const items::FurnaceState& f = furnaces.at(p.container);
            snap.kind = net::ContainerKind::Furnace;
            snap.voxel = p.container;
            for (const items::ItemStack& st : f.slots)
                snap.slots.push_back(slotStateOf(st));
            snap.burn = gauge(f.burnLeft, f.burnTotal);
            snap.cook = gauge(f.cookSeconds, config->smeltSeconds);
        }
        auto [it, fresh] = containerSent.try_emplace(p.id);
        if (fresh && snap.kind == net::ContainerKind::None)
            it->second = snap; // never had one open: nothing to say
        if (it->second == snap)
            continue;
        it->second = snap;
        out.push_back(snap);
    }
}

// ---- Trading ----------------------------------------------------------------

std::optional<Sim::Impl::VillagerView> Sim::Impl::villager(net::EntityId id) const {
    std::optional<creatures::CreatureInfo> info = creatureSystem->info(id);
    if (!info || info->state.health == 0)
        return std::nullopt;
    const creatures::ArchetypeDesc& a = creatureSystem->catalog().get(info->state.archetype);
    if (a.temperament != creatures::Temperament::Villager)
        return std::nullopt;
    VillagerView v;
    v.min = info->state.position - vec3(a.halfWidth, 0.0f, a.halfWidth);
    v.max = info->state.position + vec3(a.halfWidth, a.height, a.halfWidth);
    v.info = std::move(*info);
    return v;
}

// Awake and within reach of the player's eye.
bool Sim::Impl::canTradeWith(const PlayerInfo& p, const VillagerView& v) const {
    if (v.info.behaviour == creatures::Behaviour::Sleep)
        return false;
    const vec3 eye = eyeOf(p);
    return glm::distance(eye, glm::clamp(eye, v.min, v.max)) <= config->maxReach + 0.5f;
}

// The workstation nearest the villager's front door (or where it stands) picks
// its profession; with none in range it is a peddler (the profession without a
// workstation), or failing that one picked from its home.
items::ProfessionId Sim::Impl::professionFor(const VillagerView& v) const {
    const items::Content& content = *config->content;
    if (content.professions.empty())
        return items::kNoProfession;
    // A shopkeeper's trade is their shop's workstation (right behind them);
    // anyone else's is the workstation nearest their front door.
    const vec3 from = v.info.hasWork ? v.info.work : v.info.hasHome ? v.info.home : v.info.state.position;
    const ivec3 c = world::voxelAt(from);
    const i32 kReach = v.info.hasWork ? 2 : 5;
    items::ProfessionId best = items::kNoProfession;
    i32 bestDist = std::numeric_limits<i32>::max();
    for (i32 dy = -2; dy <= 3; ++dy)
        for (i32 dz = -kReach; dz <= kReach; ++dz)
            for (i32 dx = -kReach; dx <= kReach; ++dx) {
                const ivec3 at = c + ivec3(dx, dy, dz);
                if (!world.hasChunk(world::chunkOf(at)))
                    continue;
                const world::BlockId b = world.getBlock(at);
                if (b == world::kAir)
                    continue;
                const items::ProfessionId prof = items::professionForWorkstation(content, b);
                const i32 d = dx * dx + dy * dy + dz * dz;
                if (prof != items::kNoProfession && d < bestDist) {
                    best = prof;
                    bestDist = d;
                }
            }
    if (best != items::kNoProfession)
        return best;
    if (const items::ProfessionId fallback = items::fallbackProfession(content); fallback != items::kNoProfession)
        return fallback;
    const u64 h = hashIvec3(c.x, c.y, c.z);
    return static_cast<items::ProfessionId>(h % content.professions.size());
}

bool Sim::Impl::openTrade(PlayerInfo& p, net::EntityId entity) {
    const std::optional<VillagerView> v = villager(entity);
    if (!v)
        return false;
    if (!canTradeWith(p, *v))
        return false;
    auto it = traders.find(entity);
    if (it == traders.end()) {
        const items::ProfessionId prof = professionFor(*v);
        if (prof == items::kNoProfession)
            return false; // no trades in this content
        it = traders.emplace(entity, items::makeTrader(*config->content, prof)).first;
    }
    p.containerOpen = false;
    trading[p.id] = entity;
    return false; // the inventory itself did not change
}

bool Sim::Impl::tradeWith(PlayerInfo& p, u16 offer, u32 times) {
    auto t = trading.find(p.id);
    if (t == trading.end())
        return false;
    const std::optional<VillagerView> v = villager(t->second);
    auto tr = traders.find(t->second);
    if (!v || tr == traders.end() || !canTradeWith(p, *v))
        return false;
    u32 made = 0;
    while (made < std::min<u32>(times, 64) && items::trade(*config->content, p.inventory, tr->second, offer))
        ++made;
    if (made > 0)
        p.stats.add("trades", made);
    return made > 0;
}

// Restocks sold-out offers and forgets villagers that are gone.
void Sim::Impl::tickTraders(f32 dt) {
    if (!config->content)
        return;
    const bool sweep = tick % 30 == 0;
    for (auto it = traders.begin(); it != traders.end();) {
        if (sweep && !creatureSystem->info(it->first)) {
            it = traders.erase(it);
            continue;
        }
        items::tickTrader(it->second, dt, config->tradeRestockSeconds);
        ++it;
    }
}

void Sim::Impl::spawnDropped(vec3 at, vec3 velocity, items::ItemStack stack, f32 pickupDelaySeconds) {
    Dropped d;
    d.item.entity = nextEntity++;
    d.item.position = at;
    d.item.velocity = velocity;
    d.item.stack = stack;
    d.pickableAt = tick + ticksFor(pickupDelaySeconds);
    d.expiresAt = tick + std::max(1u, ticksFor(config->itemLifetimeSeconds));
    dropped.push_back(d);
}

// Items fall, slide to a stop and come to rest on solid ground; players
// within reach pick them up (as much as fits); old ones despawn.
void Sim::Impl::stepDropped(f32 dt) {
    if (dropped.empty())
        return;
    const items::Content* content = config->content.get();
    const f32 r2 = config->itemPickupRadius * config->itemPickupRadius;
    const world::PlayerShape shape;
    for (Dropped& d : dropped) {
        Sim::DroppedItem& it = d.item;
        if (!world.hasChunk(world::chunkOf(world::voxelAt(it.position))))
            continue; // frozen until its chunk is back
        if (solid(world::voxelAt(it.position))) {
            // Buried by a placed block: pop out on top.
            it.position.y = std::floor(it.position.y) + 1.0f + kRestHeight;
            it.velocity = vec3(0.0f);
        }
        const bool grounded =
            it.velocity.y <= 0.0f && solid(world::voxelAt(it.position - vec3(0.0f, 2.0f * kRestHeight, 0.0f)));
        if (grounded) {
            it.velocity.y = 0.0f;
            it.velocity *= std::exp(-8.0f * dt); // ground friction
            if (glm::dot(it.velocity, it.velocity) < 0.01f)
                it.velocity = vec3(0.0f);
        } else {
            it.velocity.y = std::max(it.velocity.y - 20.0f * dt, -30.0f);
        }
        vec3 next = it.position + it.velocity * dt;
        if (solid(world::voxelAt(vec3(next.x, it.position.y, it.position.z)))) {
            next.x = it.position.x;
            it.velocity.x = 0.0f;
        }
        if (solid(world::voxelAt(vec3(next.x, it.position.y, next.z)))) {
            next.z = it.position.z;
            it.velocity.z = 0.0f;
        }
        if (solid(world::voxelAt(next))) {
            next.y = it.velocity.y < 0.0f ? std::floor(next.y) + 1.0f + kRestHeight : it.position.y;
            it.velocity = vec3(0.0f);
        }
        it.position = next;
    }
    for (Dropped& d : dropped) {
        if (tick < d.pickableAt || d.item.stack.empty() || !content)
            continue;
        for (PlayerInfo& p : players) {
            if (!world::touchesWorld(p.mode))
                continue; // spectators pick nothing up
            // Distance from the item to the segment between the player's feet and eyes.
            const vec3 feet = p.move.position;
            const f32 y = std::clamp(d.item.position.y, feet.y, feet.y + shape.eyeHeight);
            const vec3 delta = d.item.position - vec3(feet.x, y, feet.z);
            if (glm::dot(delta, delta) > r2)
                continue;
            const u32 left = p.inventory.add(content->items, d.item.stack);
            if (left == d.item.stack.count)
                continue;
            d.item.stack.count = static_cast<u16>(left);
            markInventory(p.id);
            if (left == 0)
                break;
        }
    }
    std::erase_if(dropped, [&](const Dropped& d) {
        if (!d.item.stack.empty() && tick < d.expiresAt)
            return false;
        pendingDespawn.push_back(d.item.entity);
        return true;
    });
}

// Orbs fall, drift to the nearest player within SimConfig::xpAttractRadius
// and are collected within itemPickupRadius of their feet-to-eye segment.
void Sim::Impl::stepOrbs(f32 dt) {
    if (orbs.empty())
        return;
    const world::PlayerShape shape;
    const f32 pick2 = config->itemPickupRadius * config->itemPickupRadius;
    const f32 pull2 = config->xpAttractRadius * config->xpAttractRadius;
    for (Orb& o : orbs) {
        vec3& pos = o.orb.position;
        if (!world.hasChunk(world::chunkOf(world::voxelAt(pos))))
            continue;
        PlayerInfo* nearest = nullptr;
        f32 best = pull2;
        for (PlayerInfo& p : players) {
            const vec3 d = p.move.position + vec3(0.0f, 0.9f, 0.0f) - pos;
            const f32 d2 = glm::dot(d, d);
            if (d2 < best) {
                best = d2;
                nearest = &p;
            }
        }
        if (nearest) {
            const vec3 to = nearest->move.position + vec3(0.0f, 0.9f, 0.0f) - pos;
            const f32 len = std::max(glm::length(to), 0.1f);
            o.velocity += to / len * (12.0f * dt) * (1.0f - len / config->xpAttractRadius + 0.2f);
            o.velocity *= std::exp(-2.0f * dt);
        } else if (solid(world::voxelAt(pos - vec3(0.0f, 0.15f, 0.0f))) && o.velocity.y <= 0.0f) {
            o.velocity = vec3(0.0f);
        } else {
            o.velocity.y = std::max(o.velocity.y - 12.0f * dt, -20.0f);
        }
        vec3 next = pos + o.velocity * dt;
        if (!nearest && solid(world::voxelAt(next))) {
            next = pos;
            o.velocity = vec3(0.0f);
        }
        pos = next;
        for (PlayerInfo& p : players) {
            const vec3 feet = p.move.position;
            const f32 y = std::clamp(pos.y, feet.y, feet.y + shape.eyeHeight);
            const vec3 delta = pos - vec3(feet.x, y, feet.z);
            if (glm::dot(delta, delta) <= pick2) {
                giveXp(p, o.orb.points);
                o.orb.points = 0;
                break;
            }
        }
    }
    std::erase_if(orbs, [&](const Orb& o) {
        if (o.orb.points > 0 && tick < o.expiresAt)
            return false;
        pendingDespawn.push_back(o.orb.entity);
        return true;
    });
}

bool Sim::Impl::applyEdit(PlayerInfo& p, const net::EditRequest& e, net::BlockEdit& out) {
    const f32 maxReach = config->maxReach;
    const items::Content* content = config->content.get();
    const vec3 eye = eyeOf(p);
    const vec3 vmin(e.target);
    const vec3 closest = glm::clamp(eye, vmin, vmin + vec3(1.0f));
    if (glm::distance(eye, closest) > maxReach)
        return false;
    if (!world.hasChunk(world::chunkOf(e.target)))
        return false;
    const world::BlockId targetBlock = world.getBlock(e.target);

    if (e.kind == net::EditKind::Break) {
        if (targetBlock == world::kAir || registry.info(targetBlock).hardness < 0.0f)
            return false;
        items::ItemStack held = content ? p.inventory.slot(p.selectedSlot) : items::ItemStack{};
        const bool creative = p.mode == world::GameMode::Creative;
        if (content && config->checkBreakTime && !creative) { // creative breaks at once
            // Hold to break, timed here too: attack must have been held for
            // most of the break time since the last break (client frames and
            // server ticks don't line up exactly, so allow 20% and two ticks).
            MiningState& m = mining[p.id];
            const f32 need = items::breakSeconds(*content, registry, targetBlock, held) /
                             std::max(0.01f, items::miningSpeedScale(p.effects));
            if (m.heldSeconds + 2.0f / static_cast<f32>(config->tickRateHz) < need * 0.8f)
                return false;
            m.heldSeconds = 0.0f;
        }
        // Breaking a waterlogged plant (seaweed, coral fan) leaves its water behind.
        const world::BlockId remains = registry.info(targetBlock).fluid == world::Fluid::Water && fluidIds.valid()
                                           ? fluidIds.water.source
                                           : world::kAir;
        world.setBlock(e.target, remains);
        out = {e.target, remains, p.id};
        setDoorPartner(p, e.target, targetBlock, world::kAir); // the other half goes too, dropping nothing
        tracker->blockBroken(p, targetBlock);
        dropFurnace(e.target);
        dropBrewing(e.target);
        dropCampfire(e.target);
        exhaust(p, items::kExhaustBreakBlock);

        dropChest(e.target);
        if (content) {
            // Blocks that need a better tool break but drop nothing; leaves
            // roll their chance drops (sticks, saplings, apples).
            const u64 dropSeed = config->seed.value ^
                                 (static_cast<u64>(tick) * 0x9E3779B97F4A7C15ull) ^
                                 (static_cast<u64>(static_cast<u32>(e.target.x)) * 73856093u) ^
                                 (static_cast<u64>(static_cast<u32>(e.target.y)) * 19349663u << 20) ^
                                 (static_cast<u64>(static_cast<u32>(e.target.z)) * 83492791u << 40);
            std::vector<items::ItemStack> drops = items::harvestDrops(*content, targetBlock, held, dropSeed);
            // Ores (drop rules with xp) give experience when harvested, not with Gentle.
            if (const items::BlockDropRule* rule = content->dropRuleFor(targetBlock);
                !creative && rule && rule->givesXp() && items::canHarvest(*content, targetBlock, held) &&
                !items::enchantLevel(held, items::EnchantId::Gentle)) {
                const u32 span = u32{rule->xpMax} - std::min(rule->xpMin, rule->xpMax) + 1u;
                const u32 xp = rule->xpMin + static_cast<u32>(mix64(dropSeed ^ 0xE7) % span);
                if (xp > 0)
                    dropXp(vec3(e.target) + vec3(0.5f), xp);
            }
            if (!config->rules.doTileDrops || creative)
                drops.clear();
            // Tools wear one use per block that takes any time to break.
            if (!creative && items::toolOf(*content, held) && registry.info(targetBlock).hardness > 0.0f) {
                const bool broke = items::addWear(*content, held, 1);
                p.inventory.setSlot(p.selectedSlot, broke ? items::ItemStack{} : held);
                markInventory(p.id);
            }
            // The drops pop out of the block as small items on the ground and
            // go into an inventory only when a player walks up to them. They
            // can't be picked up for a moment, so they are always seen first.
            for (usize i = 0; i < drops.size(); ++i)
                spawnDropped(vec3(e.target) + vec3(0.5f, 0.3f, 0.5f), breakPopVelocity(e.target, static_cast<u32>(i)),
                             drops[i], kBreakPickupDelaySeconds);
        }
    } else if (e.kind == net::EditKind::Place) {
        if (!isAxisNormal(e.normal) || targetBlock == world::kAir)
            return false;
        // Use, not place: open or close a door, lie down in a bed, scoop or pour with a bucket.
        if (e.block == world::kAir && doors.isDoor(targetBlock))
            return useDoor(p, e.target, out);
        // Throw a lever, press a button, switch a logic block's mode.
        if (e.block == world::kAir && circuits.enabled()) {
            if (const world::BlockId used = circuits.used(targetBlock); used != world::kInvalidBlock) {
                world.setBlock(e.target, used);
                out = {e.target, used, p.id};
                editedChunks.insert(world::chunkOf(e.target));
                circuits.onBlockChanged(e.target);
                MiningState& m = mining[p.id];
                m.swings = static_cast<u8>((m.swings + 1) & net::kAnimSwingMask);
                return true;
            }
        }
        if (content && e.block == world::kAir) {
            if (content->isBed(targetBlock))
                return useBed(p, e.target);
            const items::ItemId held = p.inventory.slot(p.selectedSlot).item;
            if (held != items::kNoItem &&
                (held == content->emptyBucket || held == content->waterBucket || held == content->lavaBucket))
                return useBucket(p, e, out);
        }
        if (content && items::toolOf(*content, p.inventory.slot(p.selectedSlot)) &&
            items::toolOf(*content, p.inventory.slot(p.selectedSlot))->type == items::ToolType::Hoe)
            return applyTill(p, e, out);
        if (content && !p.inventory.slot(p.selectedSlot).empty() &&
            content->items.info(p.inventory.slot(p.selectedSlot).item).hasTag("fertilizer")) {
            applyBoneMeal(p, e); // its edits go to sideEdits
            return false;
        }
        if (content && content->isCampfire(targetBlock)) {
            useCampfire(p, e); // food goes on the fire; the world itself does not change
            return false;
        }
        if (e.block == world::kAir || e.block >= registry.size())
            return false;
        if (content) {
            // Survival: the block must come from the selected hotbar slot.
            const items::ItemStack& held = p.inventory.slot(p.selectedSlot);
            if (held.empty() || content->items.info(held.item).block != content->familyOf(e.block))
                return false;
        }
        const ivec3 at = e.target + e.normal;
        const world::BlockId there = world.getBlock(at);
        // Blocks go into air or replace water and lava.
        if (!world.hasChunk(world::chunkOf(at)) || (there != world::kAir && !world::isPureFluid(registry.info(there))))
            return false;
        // Stairs, slabs and ladders: the orientation comes from the player's view and the clicked face.
        // A door turns by the view alone, whatever face was clicked, and needs room for its top half.
        const bool door = doors.isDoor(e.block);
        const f32 placeYaw = yaw.contains(p.id) ? yaw.at(p.id) : 0.0f;
        const world::CircuitTable& circuitIds = circuits.table();
        const world::BlockId placed =
            circuitIds.isCircuit(e.block) && circuitIds.kind(e.block) != world::CircuitKind::Door
                ? world::circuitPlacement(circuitIds, e.block, placeYaw, p.pitch, e.normal)
                : world::placementVariant(registry, e.block, placeYaw, door ? ivec3(0, 1, 0) : e.normal);
        if (placed == world::kInvalidBlock)
            return false;
        // Wires, levers, buttons and plates lie on a solid block.
        if (world::circuitNeedsFloor(circuitIds.kind(placed)) &&
            (!world.hasChunk(world::chunkOf(at - ivec3(0, 1, 0))) || !registry.isSolid(world.getBlock(at - ivec3(0, 1, 0)))))
            return false;
        if (door) {
            const ivec3 above = at + ivec3(0, 1, 0);
            if (!world.hasChunk(world::chunkOf(above)) || !world.hasChunk(world::chunkOf(at - ivec3(0, 1, 0))) ||
                !registry.isSolid(world.getBlock(at - ivec3(0, 1, 0))))
                return false;
            const world::BlockId up = world.getBlock(above);
            if (up != world::kAir && !world::isPureFluid(registry.info(up)))
                return false;
            for (const PlayerInfo& other : players)
                if (world::overlapsVoxel(world::playerBounds(other.move), above))
                    return false;
        }
        // Crops go on farmland only (GrowthRules::canStay).
        if (config->growth && !config->growth->canStay([this](ivec3 q) { return blockAt(q); }, at, placed))
            return false;
        bool lift = false; // pillaring: the placer lands on the new block
        if (registry.isSolid(placed))
            for (const PlayerInfo& other : players) {
                if (!world::overlapsVoxel(world::playerBounds(other.move), at))
                    continue;
                if (other.id != p.id || !pillarPlacement(p, at))
                    return false;
                lift = true;
            }
        world.setBlock(at, placed);
        if (lift) {
            p.move.position.y = static_cast<f32>(at.y + 1);
            p.move.velocity.y = 0.0f;
            p.move.onGround = true;
        }
        out = {at, placed, p.id};
        if (door) { // the top half above
            const ivec3 above = at + ivec3(0, 1, 0);
            const world::BlockId top = doors.partner(placed);
            world.setBlock(above, top);
            sideEdits.push_back({above, top, p.id});
            editedChunks.insert(world::chunkOf(above));
            fluids.onBlockChanged(world, above, tick);
            circuits.onBlockChanged(above);
        }
        tracker->blockPlaced(p, placed);
        if (content && p.mode != world::GameMode::Creative) { // creative places without spending
            p.inventory.takeOne(p.selectedSlot);
            markInventory(p.id);
        }
        startGrowing(at, placed);
    } else {
        return false;
    }
    editedChunks.insert(world::chunkOf(out.voxel));
    fluids.onBlockChanged(world, out.voxel, tick);
    circuits.onBlockChanged(out.voxel);
    return true;
}

// Jumping and placing a block under yourself (pillaring). The client allowed
// it against where the player was when they clicked, one step before this
// command moved them: if they were clear of the voxel then and have only
// sunk into its top since (falling back down), the block goes in and they
// stand on it, as the client predicted.
bool Sim::Impl::pillarPlacement(const PlayerInfo& p, ivec3 at) const {
    if (world::overlapsVoxel(world::playerBounds(moveBeforeStep), at))
        return false;
    const f32 top = static_cast<f32>(at.y + 1);
    constexpr f32 kMaxSink = 0.6f; // more than one fall step at full speed
    return moveBeforeStep.position.y >= top - 1e-3f && p.move.position.y >= top - kMaxSink &&
           p.move.velocity.y <= 0.0f;
}

// Lying down in a bed makes it the spawn point (no block changes).
// At night the player also falls asleep (a bed in daylight only sets the spawn).
bool Sim::Impl::useBed(PlayerInfo& p, ivec3 bed) {
    if (!p.hasBed || p.bed != bed)
        chat.push_back({net::ChatKind::System, net::kInvalidPlayer, p.id, "", "Respawn point set"});
    p.hasBed = true;
    p.bed = bed;
    p.sleeping = dayLength == 0 || world::timeOfDayAt(dayClock, dayLength) >= kNightStarts;
    if (p.sleeping)
        p.stats.add("sleep");
    return false;
}

// Using either half of a door opens or closes both. A door does not close
// on a player standing in its doorway.
bool Sim::Impl::useDoor(PlayerInfo& p, ivec3 at, net::BlockEdit& out) {
    const world::BlockId was = world.getBlock(at);
    const std::optional<world::DoorPart> part = doors.part(was);
    if (!part)
        return false;
    if (part->open) {
        const ivec3 other = at + ivec3(0, doors.partnerDy(was), 0);
        for (const PlayerInfo& q : players)
            if (q.mode != world::GameMode::Spectator && (world::overlapsVoxel(world::playerBounds(q.move), at) ||
                                                         world::overlapsVoxel(world::playerBounds(q.move), other)))
                return false;
    }
    const world::BlockId now = doors.toggled(was);
    world.setBlock(at, now);
    out = {at, now, p.id};
    setDoorPartner(p, at, was, now);
    MiningState& m = mining[p.id];
    m.swings = static_cast<u8>((m.swings + 1) & net::kAnimSwingMask);
    return true;
}

void Sim::Impl::setDoorPartner(const PlayerInfo& p, ivec3 at, world::BlockId was, world::BlockId now) {
    if (!doors.isDoor(was))
        return;
    const ivec3 other = at + ivec3(0, doors.partnerDy(was), 0);
    if (!world.hasChunk(world::chunkOf(other)) || world.getBlock(other) != doors.partner(was))
        return; // a lone half (cut in two by something else): leave it be
    const world::BlockId b = now == world::kAir ? world::kAir : doors.partner(now);
    world.setBlock(other, b);
    sideEdits.push_back({other, b, p.id});
    editedChunks.insert(world::chunkOf(other));
    fluids.onBlockChanged(world, other, tick);
    circuits.onBlockChanged(other);
}

std::optional<vec3> Sim::Impl::bedSpawn(ivec3 bed) const {
    if (world.hasChunk(world::chunkOf(bed)) && !(config->content && config->content->isBed(world.getBlock(bed))))
        return std::nullopt;
    if (!world.hasChunk(world::chunkOf(bed)))
        return vec3(bed) + vec3(0.5f, 0.5f, 0.5f); // can't check while unloaded: trust the save
    auto open = [&](ivec3 v) {
        return world.hasChunk(world::chunkOf(v)) && !registry.isSolid(world.getBlock(v)) &&
               !world::isPureFluid(registry.info(world.getBlock(v)));
    };
    // Beside the bed, then on its corners (a bed across a 1-wide tunnel).
    static constexpr ivec3 kSides[8] = {{0, 0, 1},  {1, 0, 0},  {0, 0, -1}, {-1, 0, 0},
                                        {1, 0, 1},  {1, 0, -1}, {-1, 0, 1}, {-1, 0, -1}};
    for (const ivec3& d : kSides) {
        const ivec3 feet = bed + d;
        const ivec3 below = feet - ivec3(0, 1, 0);
        if (open(feet) && open(feet + ivec3(0, 1, 0)) && world.hasChunk(world::chunkOf(below)) &&
            registry.isSolid(world.getBlock(below)))
            return vec3(feet) + vec3(0.5f, 0.0f, 0.5f);
    }
    return vec3(bed) + vec3(0.5f, 0.5f, 0.5f); // on the bed itself (half a block high)
}

// An empty bucket scoops the water or lava source it is pointed at; a full
// one pours a source into the space in front of the clicked face (air or
// flowing fluid) and is empty again.
bool Sim::Impl::useBucket(PlayerInfo& p, const net::EditRequest& e, net::BlockEdit& out) {
    const items::Content& content = *config->content;
    if (!fluidIds.valid())
        return false;
    const items::ItemStack held = p.inventory.slot(p.selectedSlot);
    const world::BlockId target = world.getBlock(e.target);
    items::ItemId result = items::kNoItem;
    if (held.item == content.emptyBucket) {
        if (target == fluidIds.water.source)
            result = content.waterBucket;
        else if (target == fluidIds.lava.source)
            result = content.lavaBucket;
        if (result == items::kNoItem)
            return false;
        world.setBlock(e.target, world::kAir);
        out = {e.target, world::kAir, p.id};
    } else {
        const ivec3 at = world::isPureFluid(registry.info(target)) ? e.target : e.target + e.normal;
        if (!world.hasChunk(world::chunkOf(at)))
            return false;
        const world::BlockId there = world.getBlock(at);
        if (there != world::kAir && !world::isPureFluid(registry.info(there)))
            return false;
        const world::BlockId source = held.item == content.lavaBucket ? fluidIds.lava.source : fluidIds.water.source;
        if (there == source)
            return false;
        world.setBlock(at, source);
        out = {at, source, p.id};
        result = content.emptyBucket;
    }
    // The bucket in hand changes; from a stack of empties the full one goes elsewhere.
    if (held.count <= 1) {
        p.inventory.setSlot(p.selectedSlot, {result, 1, 0, 0});
    } else {
        p.inventory.takeOne(p.selectedSlot);
        if (p.inventory.add(content.items, {result, 1, 0, 0}) > 0)
            spawnDropped(eyeOf(p), vec3(0.0f), {result, 1, 0, 0}, config->dropPickupDelaySeconds);
    }
    markInventory(p.id);
    return true;
}

void Sim::Impl::applySign(const PlayerInfo& p, const net::SignEditRequest& req) {
    if (!world.hasChunk(world::chunkOf(req.voxel)) || !world::isSign(registry.info(world.getBlock(req.voxel))))
        return;
    const vec3 eye = eyeOf(p);
    const vec3 lo(req.voxel);
    // A little slack over the edit reach: the editor stays open while the player drifts.
    if (glm::distance(eye, glm::clamp(eye, lo, lo + vec3(1.0f))) > config->maxReach + 2.0f)
        return;
    if (signs.set(req.voxel, req.lines)) {
        const world::SignLines* now = signs.find(req.voxel);
        signChanges.push_back({req.voxel, now ? *now : world::SignLines{}});
    }
}

// Loot chests that generation placed in a new chunk (SimConfig::generatedChests).
void Sim::Impl::addGeneratedChests(world::ChunkCoord c) {
    if (!config->generatedChests || !config->content)
        return;
    std::vector<SavedChest> filled;
    structures->fillGeneratedChests(
        generator, c, [this](ivec3 v) { return chests.contains(v); }, filled);
    for (const SavedChest& chest : filled)
        chests[chest.voxel] = chest.slots;
}

void Sim::Impl::addGeneratedSigns(world::ChunkCoord c) {
    if (!config->generatedSigns)
        return;
    generatedScratch.clear();
    config->generatedSigns(generator, c, generatedScratch);
    for (const world::SignText& t : generatedScratch) {
        if (!(world::chunkOf(t.voxel) == c) || signs.find(t.voxel) || !world::isSign(registry.info(world.getBlock(t.voxel))))
            continue;
        if (signs.set(t.voxel, t.lines))
            if (const world::SignLines* now = signs.find(t.voxel))
                signChanges.push_back({t.voxel, *now});
    }
}

// Bone meal on a growing block hurries it along: a crop or stem jumps 2 to 5
// stages (never past ripe); a block that grows into something bigger (a
// sapling's tree, a ripe stem's fruit, the next piece of sugar cane) does so
// with a 45% chance. On grass it sprouts tall grass and a few flowers around.
// One bone meal is used whenever the target could grow, even when the 45%
// roll fails (as in Minecraft); nothing is used where it cannot.
bool Sim::Impl::applyBoneMeal(PlayerInfo& p, const net::EditRequest& e) {
    constexpr u32 kBigGrowthPercent = 45;
    constexpr u32 kTriesPerStage = 16; // dry farmland refuses two attempts in three
    const ivec3 up(0, 1, 0);
    const world::BlockId target = world.getBlock(e.target);
    u64 rng = mix64(config->seed.value ^ mix64(static_cast<u64>(tick) ^ 0xB0E3EA1ull ^
                                               (static_cast<u64>(static_cast<u32>(e.target.x)) << 1) ^
                                               (static_cast<u64>(static_cast<u32>(e.target.y)) << 22) ^
                                               (static_cast<u64>(static_cast<u32>(e.target.z)) << 43)));
    const auto next = [&rng] {
        rng = mix64(rng + 0x9E3779B97F4A7C15ull);
        return rng;
    };
    std::vector<std::pair<ivec3, world::BlockId>> result;
    bool used = false;
    const world::BlockId grass = registry.find("grass").value_or(world::kInvalidBlock);
    if (config->growth && target < growable.size() && growable[target]) {
        world::BlockId cur = target;
        const auto at = [&](ivec3 v) { return v == e.target ? cur : blockAt(v); };
        const u32 stages = 2 + static_cast<u32>(next() % 4);
        for (u32 s = 0; s < stages && cur < growable.size() && growable[cur]; ++s) {
            grown.clear();
            for (u32 t = 0; t < kTriesPerStage && grown.empty(); ++t)
                config->growth->grow(at, e.target, cur, next(), grown);
            if (grown.empty())
                break;
            if (grown.size() == 1 && grown[0].first == e.target) { // the next stage
                cur = grown[0].second;
                used = true;
                continue;
            }
            if (s == 0) { // something bigger: on a fresh target only
                used = true;
                if (next() % 100 < kBigGrowthPercent)
                    result = grown;
            }
            break;
        }
        if (cur != target)
            result.emplace_back(e.target, cur);
    } else if (grass != world::kInvalidBlock && target == grass && blockAt(e.target + up) == world::kAir) {
        used = true;
        const world::BlockId tallGrass = registry.find("tall_grass").value_or(world::kInvalidBlock);
        const world::BlockId flowers[2] = {registry.find("flower_red").value_or(tallGrass),
                                           registry.find("flower_gold").value_or(tallGrass)};
        for (u32 i = 0; i < 24 && tallGrass != world::kInvalidBlock; ++i) {
            const ivec3 d(static_cast<i32>(next() % 7) - 3, 0, static_cast<i32>(next() % 7) - 3);
            const u64 pick = next();
            for (i32 dy = 1; dy >= -1; --dy) {
                const ivec3 v = e.target + d + ivec3(0, dy, 0);
                if (blockAt(v) != grass || blockAt(v + up) != world::kAir)
                    continue;
                if (std::none_of(result.begin(), result.end(), [&](const auto& r) { return r.first == v + up; }))
                    result.emplace_back(v + up, pick % 8 == 0 ? flowers[(pick >> 8) % 2] : tallGrass);
                break;
            }
        }
    }
    if (!used)
        return false;
    for (const auto& [v, b] : result) {
        if (b >= registry.size() || !world.hasChunk(world::chunkOf(v)) || world.getBlock(v) == b)
            continue;
        world.setBlock(v, b);
        sideEdits.push_back({v, b, p.id});
        editedChunks.insert(world::chunkOf(v));
        fluids.onBlockChanged(world, v, tick);
        circuits.onBlockChanged(v);
        startGrowing(v, b);
    }
    p.inventory.takeOne(p.selectedSlot);
    markInventory(p.id);
    MiningState& m = mining[p.id];
    m.swings = static_cast<u8>((m.swings + 1) & net::kAnimSwingMask);
    return true;
}

// A hoe on the top face of dirt or grass (with air above) makes farmland.
bool Sim::Impl::applyTill(PlayerInfo& p, const net::EditRequest& e, net::BlockEdit& out) {
    const items::Content& content = *config->content;
    const world::BlockId target = world.getBlock(e.target);
    const world::BlockId tilled = content.tilledFrom(target);
    if (tilled == world::kInvalidBlock || e.normal != ivec3(0, 1, 0))
        return false;
    const ivec3 above = e.target + ivec3(0, 1, 0);
    if (!world.hasChunk(world::chunkOf(above)) || world.getBlock(above) != world::kAir)
        return false;
    world.setBlock(e.target, tilled);
    out = {e.target, tilled, p.id};
    items::ItemStack held = p.inventory.slot(p.selectedSlot);
    const bool broke = items::addWear(content, held, 1);
    p.inventory.setSlot(p.selectedSlot, broke ? items::ItemStack{} : held);
    markInventory(p.id);
    MiningState& m = mining[p.id];
    m.swings = static_cast<u8>((m.swings + 1) & net::kAnimSwingMask);
    editedChunks.insert(world::chunkOf(out.voxel));
    fluids.onBlockChanged(world, out.voxel, tick);
    circuits.onBlockChanged(out.voxel);
    return true;
}

void Sim::Impl::tickBreath(PlayerInfo& p, net::Tick now) {
    const world::Immersion imm = world::playerImmersion(p.move, [this](ivec3 v) { return fluid(v); });
    if (imm.eyes && imm.fluid == world::Fluid::Water && !p.effects.has(items::EffectType::WaterBreathing)) {
        // Gills: each level skips losing air on that many ticks of every level + 1.
        u32 gills = 0;
        if (config->content)
            gills = static_cast<u32>(items::gillsBreathBonus(p.inventory.armor()) / 15.0f);
        if (p.breath > 0) {
            if (gills == 0 || now % (gills + 1) == 0)
                --p.breath;
        } else if (now % kDrownIntervalTicks == 0)
            damagePlayer(p, kDrownDamage, creatures::DamageCause::Drown);
    } else {
        p.breath = static_cast<u16>(std::min<u32>(kMaxBreathTicks, u32{p.breath} + kBreathRefillPerTick));
    }
    if (imm.feet && imm.fluid == world::Fluid::Lava && now % kLavaIntervalTicks == 0)
        damagePlayer(p, kLavaDamage, creatures::DamageCause::Lava);
}

// The origin when it is dry (the home town's plaza stands there), else spiral
// out from the origin in 4 m steps (up to 512 m) for a column whose
// ground is above sea level, flat (neighbours within one block, all above the
// sea), solid and not fluid, with two blocks of air above (no tree, no lake,
// no lava pool). Falls back to the origin column.
vec3 Sim::Impl::findDrySpawn() const {
    const i32 sea = generator.params().seaLevel;
    std::unordered_map<world::ChunkCoord, world::ChunkData, world::ChunkCoordHash> chunks;
    auto blockAt = [&](ivec3 v) {
        const world::ChunkCoord c = world::chunkOf(v);
        auto it = chunks.find(c);
        if (it == chunks.end())
            it = chunks.emplace(c, generator.generate(c)).first;
        return it->second.get(world::localOf(v));
    };
    auto tryColumn = [&](i32 x, i32 z) -> std::optional<vec3> {
        const i32 h = generator.surfaceHeight(x, z);
        if (h < sea + 1)
            return std::nullopt;
        static constexpr i32 kAround[4][2] = {{2, 0}, {-2, 0}, {0, 2}, {0, -2}};
        for (const auto& d : kAround) {
            const i32 hn = generator.surfaceHeight(x + d[0], z + d[1]);
            if (hn <= sea || std::abs(hn - h) > 1)
                return std::nullopt;
        }
        // The real top (features may add or carve a little): highest non-air in h-2..h+4.
        for (i32 y = h + 4; y >= h - 2; --y) {
            const world::BlockId b = blockAt({x, y, z});
            if (b == world::kAir)
                continue;
            const world::BlockInfo& info = registry.info(b);
            if (!info.solid || info.fluid != world::Fluid::None || y != h)
                return std::nullopt; // fluid, a plant, a tree or a structure on top
            if (blockAt({x, y + 1, z}) != world::kAir || blockAt({x, y + 2, z}) != world::kAir)
                return std::nullopt;
            return vec3(static_cast<f32>(x) + 0.5f, static_cast<f32>(y + 1), static_cast<f32>(z) + 0.5f);
        }
        return std::nullopt;
    };
    // The origin first, judged on the generated blocks: a feature pass (the
    // home town's plaza) may have levelled or raised it above the noise height.
    // It needs a dry, level 5x5 top no more than 3 above the noise or sea,
    // with two air above the centre.
    auto tryOrigin = [&]() -> std::optional<vec3> {
        const i32 h = generator.surfaceHeight(0, 0);
        for (i32 y = std::max(h, sea) + 12; y >= h - 4; --y) {
            const world::BlockId b = blockAt({0, y, 0});
            if (b == world::kAir)
                continue;
            const world::BlockInfo& info = registry.info(b);
            if (!info.solid || info.fluid != world::Fluid::None)
                return std::nullopt;
            if (y < std::max(h, sea) || y > std::max(h, sea) + 3)
                return std::nullopt; // dug out, or a tree or roof on top
            // A level 5x5 platform (a plaza, a lawn), dry at the feet.
            for (i32 dz = -2; dz <= 2; ++dz)
                for (i32 dx = -2; dx <= 2; ++dx) {
                    const world::BlockInfo& under = registry.info(blockAt({dx, y, dz}));
                    if (!under.solid || under.fluid != world::Fluid::None)
                        return std::nullopt;
                    for (i32 dy = 1; dy <= 2; ++dy)
                        if (registry.info(blockAt({dx, y + dy, dz})).fluid != world::Fluid::None)
                            return std::nullopt;
                }
            if (blockAt({0, y + 1, 0}) != world::kAir || blockAt({0, y + 2, 0}) != world::kAir)
                return std::nullopt;
            return vec3(0.5f, static_cast<f32>(y + 1), 0.5f);
        }
        return std::nullopt;
    };
    if (auto p = tryOrigin())
        return *p;
    if (auto p = tryColumn(0, 0))
        return *p;
    constexpr i32 kStep = 4;
    for (i32 r = 1; r <= 128; ++r) // square rings, nearest first
        for (i32 i = -r; i <= r; ++i)
            for (const ivec2 c : {ivec2(i, -r), ivec2(i, r), ivec2(-r, i), ivec2(r, i)})
                if (auto p = tryColumn(c.x * kStep, c.y * kStep))
                    return *p;
    return vec3(0.5f, static_cast<f32>(std::max(generator.surfaceHeight(0, 0), sea) + 1), 0.5f);
}

void Sim::Impl::addStreamedChunk(world::ChunkCoord c, world::ChunkData data, bool fromSave) {
    world.insertChunk(c, std::move(data));
    if (!fromSave) { // saved chunks (edited in an earlier session) already hold their signs and chests
        addGeneratedSigns(c);
        addGeneratedChests(c);
    }
    structures->onChunkLoaded(c);
    circuits.onChunkLoaded(world, c);
    fluidScan.push_back(c);
    if (!growable.empty()) // saplings and crops players planted, sugar cane the world grew
        growScan.push_back(c);
}

bool Sim::Impl::wantedByAnyPlayer(world::ChunkCoord c, i32 keep) const {
    const i32 keep2 = keep * keep;
    for (const PlayerInfo& p : players) {
        const ivec3 d = c.v - world::chunkOf(world::voxelAt(p.move.position)).v;
        if (d.x * d.x + d.y * d.y + d.z * d.z <= keep2)
            return true;
    }
    return false;
}

void Sim::Impl::streamChunks(i32 radius) {
    if (config->chunkWorkerThreads > 0) {
        streamChunksInBackground(radius);
        return;
    }
    // Round-robin over players, nearest chunks first, within the budget.
    u32 budget = kMaxGeneratePerTick;
    std::vector<usize> cursor(players.size(), 0);
    bool progress = true;
    while (budget > 0 && progress) {
        progress = false;
        for (usize i = 0; i < players.size() && budget > 0; ++i) {
            const std::vector<world::ChunkCoord>& list = nearList(players[i], radius);
            usize& at = cursor[i];
            while (at < list.size() && world.hasChunk(list[at]))
                ++at;
            if (at < list.size()) {
                // Saved chunks (edited in an earlier session) win over generation.
                std::optional<world::ChunkData> saved = store ? store->loadChunk(list[at]) : std::nullopt;
                const bool fromSave = saved.has_value();
                addStreamedChunk(list[at], saved ? std::move(*saved) : generator.generate(list[at]), fromSave);
                --budget;
                ++at;
                progress = true;
            }
        }
    }
}

// Workers load and generate; this thread only adds finished chunks (up to the
// same per-tick budget) and keeps the workers fed, nearest chunks first.
void Sim::Impl::streamChunksInBackground(i32 radius) {
    if (!loader)
        loader = std::make_unique<ChunkLoader>(config->chunkWorkerThreads, generator, store.get());
    const i32 keep = radius + kUnloadMarginChunks;

    // 1. Finished chunks join the world, unless every player has moved away.
    loader->collect(loaded);
    usize used = 0;
    for (; used < loaded.size() && used < kMaxGeneratePerTick; ++used) {
        ChunkLoader::Loaded& l = loaded[used];
        if (!world.hasChunk(l.coord) && wantedByAnyPlayer(l.coord, keep))
            addStreamedChunk(l.coord, std::move(l.data), l.fromSave);
    }
    // Over budget: the rest wait for the next tick, still counted as pending
    // by request() below because they are not in the world yet.
    loaded.erase(loaded.begin(), loaded.begin() + static_cast<std::ptrdiff_t>(used));
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> waiting;
    for (const ChunkLoader::Loaded& l : loaded)
        waiting.insert(l.coord);

    // 2. Forget queued chunks nobody wants any more.
    loader->prune([&](world::ChunkCoord c) { return wantedByAnyPlayer(c, keep); });

    // 3. Queue more, round-robin over players, nearest first. A short queue
    //    keeps the order fresh when players move.
    const usize maxPending = std::max<usize>(8, static_cast<usize>(loader->threadCount()) * 4);
    std::vector<usize> cursor(players.size(), 0);
    bool progress = true;
    while (loader->pendingCount() + waiting.size() < maxPending && progress) {
        progress = false;
        for (usize i = 0; i < players.size() && loader->pendingCount() + waiting.size() < maxPending; ++i) {
            const std::vector<world::ChunkCoord>& list = nearList(players[i], radius);
            usize& at = cursor[i];
            while (at < list.size() &&
                   (world.hasChunk(list[at]) || waiting.contains(list[at]) || !loader->request(list[at])))
                ++at;
            if (at < list.size()) {
                ++at;
                progress = true;
            }
        }
    }
}

void Sim::Impl::unloadFarChunks(i32 radius) {
    const i32 keep = radius + kUnloadMarginChunks;
    const i32 keep2 = keep * keep;
    std::vector<world::ChunkCoord> drop;
    world.forEachChunk([&](world::ChunkCoord c, const world::ChunkData&) {
        if (!store && editedChunks.contains(c))
            return; // nowhere to write it: keep it
        for (const PlayerInfo& p : players) {
            const ivec3 d = c.v - world::chunkOf(world::voxelAt(p.move.position)).v;
            if (d.x * d.x + d.y * d.y + d.z * d.z <= keep2)
                return;
        }
        drop.push_back(c);
    });
    for (const world::ChunkCoord& c : drop) {
        std::optional<world::ChunkData> data = world.removeChunk(c);
        fluids.onChunkUnloaded(c);
        circuits.onChunkUnloaded(c);
        structures->onChunkUnloaded(c);
        std::erase(fluidScan, c);
        std::erase(growScan, c);
        std::erase_if(growing, [&](const Growing& g) { return world::chunkOf(g.voxel) == c; });
        std::erase_if(soil, [&](const SoilWatch& w) { return world::chunkOf(w.voxel) == c; });
        if (store && data && editedChunks.erase(c) > 0)
            store->saveChunk(c, *data);
    }
}

namespace {

// /effect <name|clear> [amplifier] [seconds] [player]: status effects (cheat).
void registerEffectCommand(Sim& sim) {
    CommandInfo info;
    info.name = "effect";
    info.usage = "/effect <effect|clear> [level] [seconds] [player]";
    info.help = "Gives a status effect (speed, poison, night_vision, ...) or clears them";
    info.cheat = true;
    sim.commands().add(std::move(info), [](CommandContext& ctx) {
        if (ctx.args.empty()) {
            ctx.error("usage: /effect <effect|clear> [level] [seconds] [player]");
            return;
        }
        const PlayerInfo* target = ctx.sim.player(ctx.sender);
        if (ctx.args.size() >= 4) {
            target = ctx.sim.findPlayer(ctx.args[3]);
            if (!target) {
                ctx.error("no player called " + std::string(ctx.args[3]));
                return;
            }
        }
        if (!target) {
            ctx.error("name a player");
            return;
        }
        if (ctx.args[0] == "clear") {
            ctx.sim.clearEffects(target->entity);
            ctx.reply("cleared effects on " + target->name);
            return;
        }
        const std::optional<items::EffectType> type = items::effectFromName(ctx.args[0]);
        if (!type) {
            ctx.error("unknown effect " + std::string(ctx.args[0]));
            return;
        }
        items::EffectGrant g;
        g.type = *type;
        if (ctx.args.size() >= 2) {
            const std::optional<i32> level = parseInteger(ctx.args[1]);
            if (!level || *level < 1 || *level > 255) {
                ctx.error("level is 1..255");
                return;
            }
            g.amplifier = static_cast<u8>(*level - 1);
        }
        g.seconds = 30.0f;
        if (ctx.args.size() >= 3) {
            const std::optional<i32> secs = parseInteger(ctx.args[2]);
            if (!secs || *secs < 1 || *secs > 1000000) {
                ctx.error("seconds is 1..1000000");
                return;
            }
            g.seconds = static_cast<f32>(*secs);
        }
        if (items::isInstant(*type))
            g.seconds = 0.0f;
        ctx.sim.applyEffect(target->entity, g);
        ctx.reply("gave " + items::effectDisplayName(*type, g.amplifier) + " to " + target->name);
    });
}

} // namespace
void registerTimeCommand(CommandRegistry& registry); // /time, defined with the day clock below
void registerXpCommand(CommandRegistry& registry);   // /xp, defined below

Sim::Sim(const world::BlockRegistry& registry, const SimConfig& config) : m_config(config) {
    std::unique_ptr<world::RegionStore> store;
    net::Tick tick = 0;
    std::optional<u32> savedDayClock;
    if (!m_config.saveDir.empty()) {
        store = world::RegionStore::open(m_config.saveDir);
        if (!store) {
            DC_LOG_ERROR("sim: cannot open save directory {}; this session will not be saved",
                         m_config.saveDir.string());
        } else if (std::optional<world::WorldMeta> meta = store->loadMeta()) {
            // An existing world keeps its own seed, whatever the config asked for.
            m_config.seed.value = meta->seed;
            tick = static_cast<net::Tick>(meta->gameTick);
            savedDayClock = meta->dayClock;
            DC_LOG_INFO("sim: loaded world {} (seed {:#x}, tick {})", m_config.saveDir.string(), meta->seed, tick);
        } else {
            DC_LOG_INFO("sim: new world {} (seed {:#x})", m_config.saveDir.string(), m_config.seed.value);
        }
    }
    m_impl = std::make_unique<Impl>(registry, m_config);
    m_impl->config = &m_config;
    m_config.rules.pvp = m_config.rules.pvp || m_config.pvp;
    if (store)
        if (std::optional<std::string> text = fs::readText(m_config.saveDir / "rules.dcr"))
            decodeRules(*text, m_config);
    m_config.pvp = m_config.rules.pvp;
    if (m_config.hardcore)
        m_config.difficulty = world::Difficulty::Hard; // hardcore is always hard
    {
        Impl* im = m_impl.get();
        m_impl->tracker = std::make_unique<ProgressTracker>(m_config, registry, [im](net::ChatMessage m) {
            im->chat.push_back(std::move(m));
        });
    }
    if (store)
        if (std::optional<std::string> text = fs::readText(m_config.saveDir / "progress.dcp")) {
            std::vector<std::string> warnings;
            for (items::SavedProgress& sp : items::decodeSavedProgress(*text, &warnings))
                m_impl->savedProgress[sp.name] = std::move(sp);
            for (const std::string& w : warnings)
                DC_LOG_WARN("sim: progress.dcp {}", w);
        }
    m_impl->baseCaps = m_impl->creatureSystem->spawnCaps();
    m_impl->applySpawnCaps();
    {
        BuiltinHooks bh;
        Impl* im = m_impl.get();
        bh.kill = [im](net::PlayerId id) {
            if (PlayerInfo* p = im->findPlayer(id)) {
                p->immuneSeconds = 0.0f;
                im->damagePlayer(*p, 65535, creatures::DamageCause::Generic);
            }
        };
        bh.clear = [this, im](net::PlayerId id, items::ItemId only) -> u32 {
            PlayerInfo* p = im->findPlayer(id);
            if (!p || !m_config.content)
                return 0;
            u32 removed = 0;
            for (u32 i = 0; i < items::kTotalSlots; ++i) {
                const items::ItemStack st = p->inventory.slot(i);
                if (st.empty() || (only != items::kNoItem && st.item != only))
                    continue;
                removed += st.count;
                p->inventory.setSlot(i, {});
            }
            if (removed > 0)
                im->markInventory(id);
            return removed;
        };
        bh.yaw = [im](net::PlayerId id) {
            auto it = im->yaw.find(id);
            return it == im->yaw.end() ? 0.0f : it->second;
        };
        registerBuiltinCommands(*this, m_impl->commands, std::move(bh));
        registerProgressCommands(*this, m_impl->commands);
    }
    if (const std::optional<world::BlockId> dirt = registry.find("dirt"), grass = registry.find("grass"); dirt && grass) {
        m_impl->dirtId = *dirt;
        m_impl->grassId = *grass;
    }
    m_impl->soilRng = mix64(m_config.seed.value ^ 0x50117ull);
    if (m_config.growth) {
        m_impl->growable.assign(registry.size(), false);
        for (usize b = 1; b < registry.size(); ++b)
            m_impl->growable[b] = m_config.growth->grows(static_cast<world::BlockId>(b));
        m_impl->growRng = mix64(m_config.seed.value ^ 0x6A0F7Bull);
    }
    for (const auto& pass : m_config.featurePasses)
        m_impl->generator.addFeaturePass(pass);
    if (m_config.chunkWorkerThreads > 0)
        store = lockedStore(std::move(store)); // loader threads read it too
    m_impl->store = std::move(store);
    if (m_impl->store && m_config.content) {
        if (std::optional<std::string> text = fs::readText(m_impl->playersFile())) {
            std::vector<std::string> warnings;
            for (items::SavedPlayer& sp : items::decodeSavedPlayers(*text, m_config.content->items, &warnings))
                m_impl->savedPlayers[sp.name] = std::move(sp);
            for (const std::string& w : warnings)
                DC_LOG_WARN("sim: players.dcp {}", w);
            DC_LOG_INFO("sim: {} saved player(s)", m_impl->savedPlayers.size());
        }
        if (std::optional<std::string> text = fs::readText(m_impl->furnacesFile())) {
            std::vector<std::string> warnings;
            for (items::SavedFurnace& f : items::decodeFurnaces(*text, m_config.content->items, &warnings))
                m_impl->furnaces[f.voxel] = f.state;
            for (const std::string& w : warnings)
                DC_LOG_WARN("sim: furnaces.dcf {}", w);
        }
        if (std::optional<std::string> text = fs::readText(m_impl->brewingFile())) {
            std::vector<std::string> warnings;
            for (items::SavedBrewingStand& b : items::decodeBrewingStands(*text, m_config.content->items, &warnings))
                m_impl->brewing[b.voxel] = b.state;
            for (const std::string& w : warnings)
                DC_LOG_WARN("sim: brewing.dcb {}", w);
        }
        if (std::optional<std::string> text = fs::readText(m_impl->campfiresFile())) {
            std::vector<std::string> warnings;
            for (items::SavedCampfire& c : items::decodeCampfires(*text, m_config.content->items, &warnings))
                m_impl->campfires[c.voxel] = c.state;
            for (const std::string& w : warnings)
                DC_LOG_WARN("sim: campfires.dcf {}", w);
        }
        if (std::optional<std::string> text = fs::readText(m_impl->chestsFile())) {
            std::vector<std::string> warnings;
            for (SavedChest& c : decodeChests(*text, m_config.content->items, &warnings))
                m_impl->chests[c.voxel] = c.slots;
            for (const std::string& w : warnings)
                DC_LOG_WARN("sim: chests.dcc {}", w);
        }
        if (std::optional<std::string> text = fs::readText(m_impl->droppedFile())) {
            std::vector<std::string> warnings;
            for (const SavedDropped& d : decodeDropped(*text, m_config.content->items, &warnings)) {
                m_impl->spawnDropped(d.position, vec3(0.0f), d.stack, 0.0f);
                m_impl->dropped.back().expiresAt = tick + std::max(1u, d.ticksLeft); // m_impl->tick is set below
            }
            for (const std::string& w : warnings)
                DC_LOG_WARN("sim: dropped.dci {}", w);
        }
    }
    m_impl->structures = std::make_unique<StructureSim>(m_config, registry, m_impl->world, *m_impl->creatureSystem);
    if (m_impl->store)
        if (std::optional<std::string> text = fs::readText(m_impl->structuresFile())) {
            const std::vector<ivec3> filled = decodeFilledChests(*text);
            m_impl->structures->setFilled(filled);
        }
    Combat::Hooks hooks;
    Impl* impl = m_impl.get();
    hooks.damagePlayer = [impl](PlayerInfo& p, u16 amount, creatures::DamageCause cause) {
        impl->damagePlayer(p, amount, cause);
    };
    hooks.spawnDropped = [impl](vec3 at, vec3 vel, items::ItemStack st, f32 delay) {
        impl->spawnDropped(at, vel, st, delay);
    };
    hooks.inventoryChanged = [impl](net::PlayerId id) { impl->markInventory(id); };
    hooks.allocateId = [impl] { return impl->nextEntity++; };
    hooks.solid = [impl](ivec3 v) { return impl->solid(v); };
    hooks.stat = [this](net::PlayerId id, std::string_view key, u64 amount) { addStat(id, key, amount); };
    hooks.shieldStops = [impl](PlayerInfo& p, vec3 from, u16 amount, bool axe) {
        return impl->alchemy->shieldStops(p, from, amount, axe);
    };
    hooks.dropXp = [impl](vec3 at, u32 points) { impl->dropXp(at, points); };
    m_impl->combat = std::make_unique<Combat>(m_impl->world, m_config, *m_impl->creatureSystem, std::move(hooks),
                                              m_config.seed.value);
    Alchemy::Hooks ah;
    ah.damagePlayer = [impl](PlayerInfo& p, u16 amount, creatures::DamageCause cause) {
        impl->damagePlayer(p, amount, cause);
    };
    ah.spawnDropped = [impl](vec3 at, vec3 vel, items::ItemStack st, f32 delay) { impl->spawnDropped(at, vel, st, delay); };
    ah.inventoryChanged = [impl](net::PlayerId id) { impl->markInventory(id); };
    ah.allocateId = [impl] { return impl->nextEntity++; };
    ah.solid = [impl](ivec3 v) { return impl->solid(v); };
    ah.fluid = [impl](ivec3 v) { return impl->fluid(v); };
    m_impl->alchemy = std::make_unique<Alchemy>(m_config, *m_impl->creatureSystem, std::move(ah), m_config.seed.value);
    registerEffectCommand(*this);
    {
        Husbandry::Hooks h;
        h.spawnDropped = [impl](vec3 at, vec3 vel, items::ItemStack st, f32 delay) {
            impl->spawnDropped(at, vel, st, delay);
        };
        h.inventoryChanged = [impl](net::PlayerId id) { impl->markInventory(id); };
        h.solid = [impl](ivec3 v) { return impl->solid(v); };
        h.stat = [this](net::PlayerId id, std::string_view key) { addStat(id, key); };
        m_impl->husbandry =
            std::make_unique<Husbandry>(m_config, *m_impl->creatureSystem, std::move(h), m_config.seed.value);
    }
    // Pets, bred and fed animals come back where they were (once their chunk loads).
    if (m_impl->store)
        if (std::optional<std::string> text = fs::readText(m_impl->creaturesFile())) {
            std::vector<std::string> warnings;
            const std::vector<creatures::SavedCreature> kept = Husbandry::decode(*text, &warnings);
            m_impl->creatureSystem->restore(kept);
            for (const std::string& w : warnings)
                DC_LOG_WARN("sim: creatures.dck {}", w);
            DC_LOG_INFO("sim: {} kept creature(s)", kept.size());
        }
    {
        BossSim::Hooks bh;
        bh.damagePlayer = [impl](PlayerInfo& p, u16 amount, creatures::DamageCause cause) {
            impl->damagePlayer(p, amount, cause);
        };
        bh.push = [](PlayerInfo& p, vec3 impulse) { // like a creature's knockback (CreatureEnv::pushPlayer)
            p.move.velocity.x = impulse.x;
            p.move.velocity.z = impulse.z;
            p.move.velocity.y = std::max(p.move.velocity.y, impulse.y);
        };
        bh.shieldStops = [impl](PlayerInfo& p, vec3 from, u16 amount) {
            return impl->alchemy && impl->alchemy->shieldStops(p, from, amount, false);
        };
        bh.allocateId = [impl] { return impl->nextEntity++; };
        bh.solid = [impl](ivec3 v) { return impl->solid(v); };
        bh.announce = [this](std::string text) {
            net::ChatMessage m;
            m.kind = net::ChatKind::System;
            m.text = std::move(text);
            say(std::move(m));
        };
        m_impl->boss = std::make_unique<BossSim>(m_config, *m_impl->creatureSystem, std::move(bh), m_config.seed.value);
        if (m_impl->store)
            if (std::optional<std::string> text = fs::readText(m_impl->bossFile())) {
                if (std::optional<bool> defeated = decodeBossState(*text))
                    m_impl->boss->setDefeated(*defeated);
                else
                    DC_LOG_WARN("sim: boss.dcb is damaged; the boss is not defeated");
            }
    }
    if (m_impl->store)
        if (std::optional<std::vector<std::byte>> bytes = fs::readBinary(m_impl->signsFile())) {
            if (std::optional<std::vector<world::SignText>> list = world::decodeSigns(*bytes)) {
                for (const world::SignText& t : *list)
                    m_impl->signs.set(t.voxel, t.lines);
                DC_LOG_INFO("sim: {} sign(s)", m_impl->signs.size());
            } else {
                DC_LOG_WARN("sim: signs.dcs is damaged; sign text starts empty");
            }
        }
    if (m_impl->store)
        if (std::optional<std::vector<std::byte>> bytes = fs::readBinary(m_impl->mapFile())) {
            if (std::optional<world::MapStore> map = world::decodeMap(*bytes)) {
                m_impl->map = std::move(*map);
                DC_LOG_INFO("sim: map with {} tile(s)", m_impl->map.tileCount());
            } else {
                DC_LOG_WARN("sim: map.dcm is damaged; the map starts blank");
            }
        }
    m_impl->tick = tick;
    {
        const f32 len = m_config.dayLengthSeconds * static_cast<f32>(m_config.tickRateHz);
        m_impl->dayLength = len >= 1.0f && std::isfinite(len) ? static_cast<u32>(std::lround(len)) : 0u;
        if (savedDayClock)
            m_impl->dayClock = *savedDayClock;
        else
            setTimeOfDay(m_config.startTimeOfDay);
    }
    registerTimeCommand(commands());
    registerXpCommand(commands());
    if (m_impl->store)
        save(); // write the metadata now so the folder is a valid world from the start
}
Sim::~Sim() {
    m_impl->loader.reset(); // its threads read the generator and the store
}

net::PlayerId Sim::addPlayer(std::string_view name) {
    PlayerInfo p;
    p.id = m_impl->nextPlayer++;
    p.entity = m_impl->nextEntity++;
    p.name = std::string(name);
    p.move.position = m_impl->spawnPoint();
    // A returning player gets their inventory and position back, unless
    // someone with the same name is already playing (no duplicated items).
    auto saved = m_impl->savedPlayers.find(p.name);
    const bool nameInUse = std::any_of(m_impl->players.begin(), m_impl->players.end(),
                                       [&](const PlayerInfo& o) { return o.name == p.name; });
    if (m_config.content && saved != m_impl->savedPlayers.end() && !nameInUse) {
        p.inventory = saved->second.inventory;
        p.selectedSlot = saved->second.selectedSlot;
        p.effects = saved->second.effects;
        if (saved->second.hasHunger)
            p.hunger = saved->second.hunger;
        p.xp = saved->second.xp;
        p.enchantSeed = saved->second.enchantSeed;
        if (saved->second.hasPosition)
            p.move.position = saved->second.position;
        p.hasBed = saved->second.hasBed;
        p.bed = saved->second.bed;
        m_impl->savedPlayers.erase(saved);
    }
    {
        auto prog = m_impl->savedProgress.find(p.name);
        const bool restore = prog != m_impl->savedProgress.end() && !nameInUse;
        m_impl->tracker->join(p, restore ? &prog->second : nullptr);
        if (restore)
            m_impl->savedProgress.erase(prog);
    }
    m_impl->players.push_back(std::move(p));
    const net::PlayerId id = m_impl->players.back().id;
    if (m_config.content)
        m_impl->markInventory(id); // the owner gets its (empty) inventory with the first update
    m_impl->chat.push_back({net::ChatKind::System, net::kInvalidPlayer, net::kInvalidPlayer, "",
                            m_impl->players.back().name + " joined the game"});
    return id;
}

void Sim::removePlayer(net::PlayerId id) {
    if (PlayerInfo* p = m_impl->findPlayer(id)) {
        m_impl->pendingDespawn.push_back(p->entity);
        m_impl->returnStation(*p);
        m_impl->chat.push_back({net::ChatKind::System, net::kInvalidPlayer, net::kInvalidPlayer, "",
                                p->name + " left the game"});
        if (m_config.content)
            m_impl->savedPlayers[p->name] = m_impl->savedFrom(*p);
        m_impl->savedProgress[p->name] = m_impl->tracker->saved(*p);
    }
    m_impl->tracker->leave(id);
    m_impl->fallPeak.erase(id);
    m_impl->lastSafe.erase(id);
    std::erase_if(m_impl->players, [&](const PlayerInfo& p) { return p.id == id; });
    m_impl->combat->forget(id);
    m_impl->alchemy->forget(id);
    m_impl->husbandry->forget(id);
    m_impl->yaw.erase(id);
    m_impl->mapRow.erase(id);
    m_impl->damageCarry.erase(id);
    m_impl->near.erase(id);
    m_impl->mining.erase(id);
    m_impl->containerSent.erase(id);
    m_impl->peacefulRegen.erase(id);
    m_impl->trading.erase(id);
    std::erase(m_impl->inventoryDirty, id);
}

u32 Sim::give(net::PlayerId id, items::ItemStack stack) {
    PlayerInfo* p = m_impl->findPlayer(id);
    if (!p || !m_config.content)
        return stack.count;
    const u32 left = p->inventory.add(m_config.content->items, stack);
    if (left != stack.count)
        m_impl->markInventory(id);
    return left;
}

void Sim::giveXp(net::PlayerId id, u32 points) {
    if (PlayerInfo* p = m_impl->findPlayer(id))
        m_impl->giveXp(*p, points);
}

void Sim::dropXp(vec3 position, u32 points) {
    m_impl->dropXp(position, points);
}

std::vector<Sim::XpOrb> Sim::xpOrbs() const {
    std::vector<XpOrb> out;
    for (const Impl::Orb& o : m_impl->orbs)
        out.push_back(o.orb);
    return out;
}

const items::FurnaceState* Sim::furnace(ivec3 voxel) const {
    auto it = m_impl->furnaces.find(voxel);
    return it == m_impl->furnaces.end() ? nullptr : &it->second;
}

const items::BrewingState* Sim::brewingStand(ivec3 voxel) const {
    auto it = m_impl->brewing.find(voxel);
    return it == m_impl->brewing.end() ? nullptr : &it->second;
}

bool Sim::applyEffect(net::EntityId target, const items::EffectGrant& grant) {
    return m_impl->alchemy->applyEffect(m_impl->players, target, grant);
}

const items::EffectState* Sim::effects(net::EntityId target) const {
    return m_impl->alchemy->effectsOf(m_impl->players, target);
}

void Sim::clearEffects(net::EntityId target) {
    m_impl->alchemy->clear(m_impl->players, target);
}

const items::CampfireState* Sim::campfire(ivec3 voxel) const {
    auto it = m_impl->campfires.find(voxel);
    return it == m_impl->campfires.end() ? nullptr : &it->second;
}

bool Sim::hardcore() const { return m_config.hardcore; }

void Sim::setGameMode(net::PlayerId id, world::GameMode mode) {
    PlayerInfo* p = m_impl->findPlayer(id);
    if (!p || p->mode == mode)
        return;
    p->mode = mode;
    if (mode != world::GameMode::Survival) {
        p->health = p->maxHealth;
        p->breath = kMaxBreathTicks;
        p->drawSeconds = p->eatSeconds = 0.0f;
    }
    if (mode == world::GameMode::Spectator)
        p->containerOpen = false;
    m_impl->chat.push_back({net::ChatKind::Feedback, net::kInvalidPlayer, id, "",
                            std::format("Your game mode is now {}", world::gameModeName(mode))});
}

void Sim::addStat(net::PlayerId id, std::string_view key, u64 amount) {
    if (PlayerInfo* p = m_impl->findPlayer(id))
        p->stats.add(key, amount);
}

bool Sim::grantAdvancement(net::PlayerId id, std::string_view name) {
    PlayerInfo* p = m_impl->findPlayer(id);
    return p && m_impl->tracker->grant(*p, name);
}

bool Sim::revokeAdvancement(net::PlayerId id, std::string_view name) {
    PlayerInfo* p = m_impl->findPlayer(id);
    return p && m_impl->tracker->revoke(*p, name);
}

std::vector<Sim::Projectile> Sim::projectiles() const {
    std::vector<Projectile> out = m_impl->combat->projectiles();
    m_impl->boss->appendProjectiles(out);
    return out;
}

BossStatus Sim::bossStatus() const { return m_impl->boss->status(); }

std::vector<Sim::DroppedItem> Sim::droppedItems() const {
    std::vector<DroppedItem> out;
    for (const Impl::Dropped& d : m_impl->dropped)
        out.push_back(d.item);
    return out;
}

net::InventorySnapshot snapshotOf(net::PlayerId player, const items::Inventory& inventory) {
    net::InventorySnapshot s;
    s.player = player;
    s.slots.reserve(items::kInventorySlots);
    for (const items::ItemStack& st : inventory.slots())
        s.slots.push_back(slotStateOf(st));
    return s;
}

const PlayerInfo* Sim::player(net::PlayerId id) const {
    return m_impl->findPlayer(id);
}

std::span<const PlayerInfo> Sim::players() const {
    return m_impl->players;
}

TickResult Sim::tick(std::span<const net::PlayerCommand> commands) {
    DC_PROFILE_ZONE();
    Impl& s = *m_impl;
    TickResult r;
    const f32 dt = tickSeconds();
    const auto solid = [&s](ivec3 v) { return s.collision(v); };
    const auto fluid = [&s](ivec3 v) { return s.fluid(v); };

    // Commands in (player, sequence) order so a batch replays exactly as the client predicted it.
    s.sorted.assign(commands.begin(), commands.end());
    std::stable_sort(s.sorted.begin(), s.sorted.end(),
                     [](const net::PlayerCommand& a, const net::PlayerCommand& b) {
                         return a.player != b.player ? a.player < b.player : a.sequence < b.sequence;
                     });
    std::vector<net::PlayerId> commanded;
    for (const net::PlayerCommand& command : s.sorted) {
        PlayerInfo* p = s.findPlayer(command.player);
        if (!p)
            continue;
        if (commanded.empty() || commanded.back() != p->id)
            commanded.push_back(p->id);
        if (command.sequence <= p->lastSequence)
            continue;
        p->lastSequence = command.sequence;
        // Game modes (workstream Q2): spectators fly through everything and
        // touch nothing; creative players may always fly.
        const net::PlayerCommand* cmd = &command;
        net::PlayerCommand limited;
        if (!world::touchesWorld(p->mode)) {
            limited = command;
            limited.edit = {};
            limited.inventory = {};
            limited.sign = {};
            limited.attack = false;
            limited.use = false;
            cmd = &limited;
            p->containerOpen = false;
        }
        const net::PlayerCommand& c = *cmd;
        if (c.wantStats)
            s.tracker->wantStats(p->id);
        if (p->sleeping && (c.move.jump || glm::length(c.move.move) > 0.1f))
            p->sleeping = false; // getting up
        world::MoveInput move = c.move;
        move.noclip = p->mode == world::GameMode::Spectator;
        move.fly = move.fly || move.noclip;
        move.pitch = c.pitch; // not on the wire inside MoveInput (swimming follows the look)
        s.alchemy->prepareMove(*p);
        if (s.hungerOn() && !items::canSprint(p->hunger.food))
            move.sprint = false; // too hungry to sprint (the client predicts the same)
        const world::MoveState before = p->move;
        s.moveBeforeStep = before;
        p->move = world::stepMovement(p->move, move, world::CollisionQuery(solid), world::FluidQuery(fluid), dt);
        s.movementExhaustion(*p, before, move);
        s.tracker->moved(*p, before, move, !move.noclip && world::playerImmersion(p->move, world::FluidQuery(fluid)).waist);
        s.trackFall(*p, before);
        s.trackSafeSpot(*p);
        p->pitch = glm::clamp(c.pitch, -1.5707964f, 1.5707964f);
        s.yaw[p->id] = c.move.yaw;
        p->selectedSlot = static_cast<u8>(std::min<u32>(c.selectedSlot, items::kHotbarSlots - 1));
        if (c.inventory.op != net::InventoryOp::None && s.applyInventory(*p, c.inventory))
            s.markInventory(p->id);
        s.trackAttack(*p, c.attack, dt);
        net::BlockEdit edit;
        if (c.edit.kind != net::EditKind::None && s.applyEdit(*p, c.edit, edit)) {
            r.edits.push_back(edit);
            s.dropStaleSigns(std::span(&edit, 1));
            // A crop on broken farmland pops off, sugar cane whose water was filled in too.
            s.breakUnsupportedAround(edit.voxel, r.edits);
        }
        if (!s.sideEdits.empty()) { // bone meal, a door's other half
            r.edits.insert(r.edits.end(), s.sideEdits.begin(), s.sideEdits.end());
            s.sideEdits.clear();
        }
        // After the edit: a sign placed in this command can take its text at once.
        if (c.sign.set)
            s.applySign(*p, c.sign);
        if (!c.chat.empty())
            chatFrom(*this, p->id, c.chat);
        if (!c.attack)
            s.mining[p->id].heldSeconds = 0.0f; // after the edit: the releasing tick may carry the break
        // A use press aimed at an animal (feeding, shearing, milking, a pet) is
        // not also a bow draw or a bite of food.
        net::PlayerCommand afterAnimals = c;
        if (s.husbandry->command(*p, c.move.yaw, c))
            afterAnimals.use = false;
        const u8 swingsBefore = s.combat->animOf(p->id);
        // The shield first: behind a raised (or rising) shield there are no
        // swings (Minecraft rules; the blind playtest of 2026-12-16 found
        // attacking and blocking both worked at once).
        s.alchemy->command(*p, c.move.yaw, afterAnimals, dt);
        net::PlayerCommand combatCmd = afterAnimals;
        if (p->shieldUpSeconds > 0.0f)
            combatCmd.attack = false;
        s.combat->command(*p, s.players, c.move.yaw, combatCmd, dt);
        if (s.combat->animOf(p->id) != swingsBefore)
            s.exhaust(*p, items::kExhaustAttack);
        s.stepEating(*p, afterAnimals.use, dt);
    }

    r.tick = ++s.tick;
    s.stepPeaceful(dt);
    for (PlayerInfo& p : s.players) {
        if (p.mode != world::GameMode::Survival) {
            p.breath = kMaxBreathTicks; // creative and spectator players never drown
            continue;
        }
        s.tickBreath(p, s.tick);
        s.tickHunger(p, dt);
    }
    s.tracker->tick(s.players, s.tick, s.generator);
    s.streamChunks(m_config.viewRadiusChunks);

    // Fluids: newly loaded chunks first (a few per tick), then due flow steps.
    const usize scans = std::min<usize>(s.fluidScan.size(), kFluidScansPerTick);
    for (usize i = 0; i < scans; ++i)
        s.fluids.onChunkLoaded(s.world, s.fluidScan[i], s.tick);
    s.fluidScan.erase(s.fluidScan.begin(), s.fluidScan.begin() + static_cast<std::ptrdiff_t>(scans));
    if (m_config.growth) {
        const usize growScans = std::min<usize>(s.growScan.size(), kGrowScansPerTick);
        for (usize i = 0; i < growScans; ++i)
            s.scanForGrowing(s.growScan[i]);
        s.growScan.erase(s.growScan.begin(), s.growScan.begin() + static_cast<std::ptrdiff_t>(growScans));
        s.stepGrowth(r.edits);
    }
    const usize firstFluidEdit = r.edits.size();
    r.fluidUpdates = s.fluids.step(s.world, s.tick, m_config.fluidUpdatesPerTick, r.edits);
    r.fluidPending = static_cast<u32>(s.fluids.pending());
    const usize fluidEnd = r.edits.size();
    for (usize i = firstFluidEdit; i < fluidEnd; ++i) {
        s.editedChunks.insert(world::chunkOf(r.edits[i].voxel));
        // Water that drained away: sugar cane beside it pops off.
        if (m_config.growth && r.edits[i].block < s.registry.size() &&
            s.registry.info(r.edits[i].block).fluid != world::Fluid::Water)
            s.breakUnsupportedAround(r.edits[i].voxel, r.edits);
    }
    s.dropStaleSigns(std::span(r.edits).subspan(firstFluidEdit));
    // Circuits: switches, logic blocks, wires and what they power; then hoppers.
    s.stepCircuits(r.edits);
    s.stepHoppers();
    // Grass regrowth: due soil first, then every change this tick (its own
    // included, so grass spreads on from where it just grew).
    s.stepSoil(r.edits);
    for (usize i = 0; i < r.edits.size(); ++i)
        s.noteSoil(r.edits[i].voxel);
    r.signs = std::move(s.signChanges);
    s.signChanges.clear();
    if (s.tick % kUnloadIntervalTicks == 0)
        s.unloadFarChunks(m_config.viewRadiusChunks);
    s.world.drainDirty(s.dirty); // nothing consumes the server's dirty queue until saving lands
    s.dirty.clear();

    // Creatures see every player, then think and move.
    s.observers.clear();
    for (const PlayerInfo& p : s.players) {
        s.observers.emplace_back(p.id, p.entity, p.move.position, Husbandry::ownerKey(p.name),
                                 s.husbandry->heldName(p));
        s.observers.back().targetable = world::canBeHurt(p.mode);
    }
    if (s.dayLength > 0 && m_config.rules.doDaylightCycle)
        ++s.dayClock;
    // Everyone asleep for a few seconds at night: morning comes.
    const bool allAsleep = !s.players.empty() && std::all_of(s.players.begin(), s.players.end(),
                                                             [](const PlayerInfo& p) { return p.sleeping; });
    s.sleepTicks = allAsleep ? s.sleepTicks + 1 : 0u;
    if (s.dayLength > 0 && s.sleepTicks >= s.ticksFor(kSleepSeconds)) {
        setTimeOfDay(0.0f);
        for (PlayerInfo& p : s.players)
            p.sleeping = false;
        s.sleepTicks = 0;
    }
    s.creatureSystem->tick(s.tick, dt, s.observers);
    s.structures->tick(dt, s.players);
    s.combat->tick(s.players, s.tick, dt);
    s.alchemy->tick(s.players, dt);
    s.husbandry->tick();
    s.stepOrbs(dt); // before player states, so a collected orb shows in this tick's level
    s.boss->tick(s.players, s.combat->deaths(), dt);

    for (const PlayerInfo& p : s.players) {
        net::EntityState e;
        e.id = p.entity;
        e.kind = net::EntityKind::Player;
        e.owner = p.id;
        e.position = p.move.position;
        e.velocity = p.move.velocity;
        auto yaw = s.yaw.find(p.id);
        e.yaw = yaw == s.yaw.end() ? 0.0f : yaw->second;
        e.pitch = p.pitch;
        e.onGround = p.move.onGround;
        e.crouching = p.move.crouching;
        e.health = p.health;
        e.maxHealth = p.maxHealth;
        e.breath = static_cast<u8>(u32{p.breath} * 255u / kMaxBreathTicks);
        e.food = s.hungerOn() ? p.hunger.food : items::kMaxFood;
        e.mode = static_cast<u8>(p.mode);
        {
            const items::XpLevel lv = items::xpLevelOf(p.xp);
            e.xpLevel = static_cast<u16>(std::min<u32>(lv.level, 0xFFFF));
            e.xpBar = static_cast<u8>(std::clamp(lv.progress, 0.0f, 1.0f) * 255.0f);
        }
        if (s.config->content) {
            e.item = p.inventory.slot(p.selectedSlot).item;
            for (u32 a = 0; a < items::kArmorSlots; ++a)
                e.armor[a] = p.inventory.armor()[a].item;
        }
        {
            // Swings: mining/attack (held) plus bow shots; bit 7 while drawing.
            u8 swings = s.combat->animOf(p.id);
            if (auto m = s.mining.find(p.id); m != s.mining.end())
                swings = static_cast<u8>(swings + m->second.swings);
            e.anim = static_cast<u8>((swings & net::kAnimSwingMask) | (p.drawSeconds > 0.0f ? net::kAnimDrawingBow : 0));
        }
        r.entities.push_back(e);
        if (std::find(commanded.begin(), commanded.end(), p.id) != commanded.end())
            r.acks.push_back({p.id, p.lastSequence, p.move});
    }
    s.creatureSystem->appendStates(r.entities);
    s.combat->appendStates(r.entities);
    s.alchemy->decorate(s.players, r.entities);
    s.alchemy->appendStates(r.entities);
    s.alchemy->effectUpdates(s.players, r.effects);
    s.boss->appendStates(r.entities);
    s.tickFurnaces(dt);
    s.tickBrewing(dt);
    s.tickCampfires(dt);
    s.tickMap();
    s.tickTraders(dt);

    if (s.tick % 64 == 0)
        s.sweepChests();
    if (m_config.content)
        s.containerUpdates(r.containers);
    for (net::PlayerId id : s.inventoryDirty)
        if (PlayerInfo* p = s.findPlayer(id)) {
            r.inventories.push_back(snapshotOf(id, p->inventory));
            s.tracker->inventoryChanged(*p);
        }
    s.inventoryDirty.clear();
    s.stepDropped(dt);
    for (const Impl::Orb& o : s.orbs) {
        net::EntityState e;
        e.id = o.orb.entity;
        e.kind = net::EntityKind::XpOrb;
        e.position = o.orb.position;
        e.velocity = o.velocity;
        e.count = o.orb.points;
        r.entities.push_back(e);
    }
    for (const Impl::Dropped& d : s.dropped) {
        net::EntityState e;
        e.id = d.item.entity;
        e.kind = net::EntityKind::Item;
        e.position = d.item.position;
        e.velocity = d.item.velocity;
        e.onGround = d.item.velocity == vec3(0.0f);
        e.item = d.item.stack.item;
        e.count = d.item.stack.count;
        r.entities.push_back(e);
    }
    r.despawned = std::move(s.pendingDespawn);
    s.pendingDespawn.clear();
    s.creatureSystem->drainDespawned(r.despawned);
    s.combat->drainDespawned(r.despawned);
    s.tracker->appendSnapshots(s.players, s.tick, r.progress);
    s.alchemy->drainDespawned(r.despawned);
    s.boss->drainDespawned(r.despawned);
    r.chat = std::move(s.chat);
    s.chat.clear();
    return r;
}

std::vector<world::ChunkCoord> Sim::chunksNear(net::PlayerId id) const {
    PlayerInfo* p = m_impl->findPlayer(id);
    if (!p)
        return {};
    return m_impl->nearList(*p, m_config.viewRadiusChunks);
}

const world::World& Sim::world() const {
    return m_impl->world;
}
const worldgen::Generator& Sim::generator() const {
    return m_impl->generator;
}
creatures::CreatureSystem& Sim::creatureSystem() {
    return *m_impl->creatureSystem;
}
const creatures::CreatureSystem& Sim::creatureSystem() const {
    return *m_impl->creatureSystem;
}

void Sim::damagePlayer(net::PlayerId id, u16 amount, creatures::DamageCause cause) {
    if (PlayerInfo* p = m_impl->findPlayer(id))
        m_impl->damagePlayer(*p, amount, cause);
}

const world::SignStore& Sim::signs() const {
    return m_impl->signs;
}

const world::MapStore& Sim::map() const {
    return m_impl->map;
}

net::PlayerHome Sim::home(net::PlayerId player) const {
    net::PlayerHome h;
    h.player = player;
    // The bed this player last slept in (workstream E keeps it while it is
    // still a bed), else the world spawn.
    if (const PlayerInfo* p = m_impl->findPlayer(player); p && p->hasBed) {
        h.position = p->bed;
        h.bed = true;
        return h;
    }
    h.position = ivec3(glm::floor(m_impl->spawnPoint()));
    return h;
}

net::Tick Sim::currentTick() const {
    return m_impl->tick;
}

bool Sim::save() {
    Impl& s = *m_impl;
    if (!s.store)
        return m_config.saveDir.empty(); // nothing to save to is only an error if saving was asked for
    DC_PROFILE_ZONE();
    bool ok = true;
    usize written = 0;
    for (const world::ChunkCoord& c : s.editedChunks)
        if (const world::ChunkData* data = s.world.findChunk(c)) {
            ok &= s.store->saveChunk(c, *data);
            ++written;
        }
    world::WorldMeta meta;
    meta.seed = m_config.seed.value;
    meta.gameTick = s.tick;
    meta.dayClock = s.dayClock;
    ok &= s.store->saveMeta(meta);
    ok &= fs::writeTextAtomic(s.rulesFile(), encodeRules(m_config));
    if (m_config.content) {
        // Everyone who has played in this world; live players win over older records.
        std::unordered_map<std::string, items::SavedPlayer> byName = s.savedPlayers;
        for (const PlayerInfo& p : s.players)
            byName[p.name] = s.savedFrom(p);
        std::vector<items::SavedPlayer> all;
        for (auto& [name, sp] : byName)
            all.push_back(std::move(sp));
        std::sort(all.begin(), all.end(), [](const auto& x, const auto& y) { return x.name < y.name; });
        ok &= fs::writeTextAtomic(s.playersFile(), items::encodeSavedPlayers(all, m_config.content->items));
        std::vector<items::SavedFurnace> furnaces;
        for (const auto& [v, f] : s.furnaces)
            if (!f.empty() || f.burning())
                furnaces.push_back({v, f});
        std::sort(furnaces.begin(), furnaces.end(), [](const items::SavedFurnace& x, const items::SavedFurnace& y) {
            return std::tie(x.voxel.x, x.voxel.y, x.voxel.z) < std::tie(y.voxel.x, y.voxel.y, y.voxel.z);
        });
        ok &= fs::writeTextAtomic(s.furnacesFile(), items::encodeFurnaces(furnaces, m_config.content->items));
        std::vector<items::SavedBrewingStand> stands;
        for (const auto& [v, b] : s.brewing)
            if (!b.empty() || b.fuel > 0)
                stands.push_back({v, b});
        std::sort(stands.begin(), stands.end(), [](const items::SavedBrewingStand& x, const items::SavedBrewingStand& y) {
            return std::tie(x.voxel.x, x.voxel.y, x.voxel.z) < std::tie(y.voxel.x, y.voxel.y, y.voxel.z);
        });
        ok &= fs::writeTextAtomic(s.brewingFile(), items::encodeBrewingStands(stands, m_config.content->items));
        std::vector<items::SavedCampfire> campfires;
        for (const auto& [v, c] : s.campfires)
            if (!c.empty())
                campfires.push_back({v, c});
        std::sort(campfires.begin(), campfires.end(), [](const items::SavedCampfire& x, const items::SavedCampfire& y) {
            return std::tie(x.voxel.x, x.voxel.y, x.voxel.z) < std::tie(y.voxel.x, y.voxel.y, y.voxel.z);
        });
        ok &= fs::writeTextAtomic(s.campfiresFile(), items::encodeCampfires(campfires, m_config.content->items));

        std::vector<SavedChest> chests;
        for (const auto& [v, slots] : s.chests)
            if (!chestEmpty(slots))
                chests.push_back({v, slots});
        std::sort(chests.begin(), chests.end(), [](const SavedChest& x, const SavedChest& y) {
            return std::tie(x.voxel.x, x.voxel.y, x.voxel.z) < std::tie(y.voxel.x, y.voxel.y, y.voxel.z);
        });
        ok &= fs::writeTextAtomic(s.chestsFile(), encodeChests(chests, m_config.content->items));

        // Items on the ground (a death pile survives quitting; blind playtest 2026-12-16).
        std::vector<SavedDropped> dropped;
        for (const Impl::Dropped& d : s.dropped)
            dropped.push_back({d.item.position, d.expiresAt > s.tick ? static_cast<u32>(d.expiresAt - s.tick) : 1u,
                               d.item.stack});
        ok &= fs::writeTextAtomic(s.droppedFile(), encodeDropped(dropped, m_config.content->items));
    }
    if (m_config.bossLair)
        ok &= fs::writeTextAtomic(s.bossFile(), encodeBossState(s.boss->defeated()));
    if (m_config.generatedChests) {
        const std::vector<ivec3> filled = s.structures->filled();
        ok &= fs::writeTextAtomic(s.structuresFile(), encodeFilledChests(filled));
    }
    {
        // Game modes, statistics and advancements of everyone who has played here.
        std::unordered_map<std::string, items::SavedProgress> byName = s.savedProgress;
        for (const PlayerInfo& p : s.players)
            byName[p.name] = s.tracker->saved(p);
        std::vector<items::SavedProgress> all;
        for (auto& [name, sp] : byName)
            all.push_back(std::move(sp));
        std::sort(all.begin(), all.end(), [](const auto& x, const auto& y) { return x.name < y.name; });
        ok &= fs::writeTextAtomic(s.progressFile(), items::encodeSavedProgress(all));
    }
    {
        std::vector<creatures::SavedCreature> kept;
        s.creatureSystem->savePersistent(kept);
        ok &= fs::writeTextAtomic(s.creaturesFile(), Husbandry::encode(kept));
    }
    {
        std::vector<world::SignText> all = s.signs.all();
        std::sort(all.begin(), all.end(), [](const world::SignText& a, const world::SignText& b) {
            return std::tie(a.voxel.x, a.voxel.y, a.voxel.z) < std::tie(b.voxel.x, b.voxel.y, b.voxel.z);
        });
        ok &= fs::writeBinaryAtomic(s.signsFile(), world::encodeSigns(all));
    }
    if (s.map.tileCount() > 0)
        ok &= fs::writeBinaryAtomic(s.mapFile(), world::encodeMap(s.map));
    ok &= s.store->flush();
    if (ok)
        s.editedChunks.clear();
    else
        DC_LOG_ERROR("sim: saving {} failed", m_config.saveDir.string());
    DC_LOG_INFO("sim: saved {} chunk(s) to {}", written, m_config.saveDir.string());
    return ok;
}

world::Difficulty Sim::difficulty() const { return m_config.difficulty; }

void Sim::setDifficulty(world::Difficulty difficulty) {
    if (difficulty == m_config.difficulty || m_config.hardcore) // hardcore stays on Hard
        return;
    m_config.difficulty = difficulty;
    m_impl->applySpawnCaps();
    say({net::ChatKind::System, net::kInvalidPlayer, net::kInvalidPlayer, "",
         "The difficulty is now " + std::string(world::difficultyName(difficulty))});
}

const world::GameRules& Sim::rules() const { return m_config.rules; }

void Sim::setRules(const world::GameRules& rules) {
    m_config.rules = rules;
    m_config.pvp = rules.pvp; // combat reads SimConfig::pvp
    m_impl->applySpawnCaps();
}

bool Sim::cheatsAllowed() const { return m_config.cheats; }
void Sim::setCheatsAllowed(bool allowed) { m_config.cheats = allowed; }

void Sim::say(net::ChatMessage message) {
    if (message.fromName.empty() && message.from != net::kInvalidPlayer)
        if (const PlayerInfo* p = m_impl->findPlayer(message.from))
            message.fromName = p->name;
    m_impl->chat.push_back(std::move(message));
}

CommandResult Sim::runCommand(net::PlayerId sender, std::string_view line) {
    CommandResult result;
    while (!line.empty() && line.front() == ' ')
        line.remove_prefix(1);
    if (!line.empty() && line.front() == '/')
        line.remove_prefix(1);
    const usize nameEnd = std::min(line.find(' '), line.size());
    const std::string_view name = line.substr(0, nameEnd);
    std::string_view rest = line.substr(nameEnd);
    while (!rest.empty() && rest.front() == ' ')
        rest.remove_prefix(1);
    const std::vector<std::string_view> args = splitCommandWords(rest);

    const CommandInfo* info = m_impl->commands.find(name);
    const CommandHandler* handler = m_impl->commands.handler(name);
    if (!info || !handler) {
        result.errors.push_back(std::format("Unknown command /{}. Type /help for a list.", name));
    } else if (info->cheat && !m_config.cheats && sender != net::kInvalidPlayer) {
        result.errors.push_back(std::format("/{} needs cheats, which are off in this world", info->name));
    } else {
        CommandContext ctx{*this, sender, name, args, rest, {}, {}};
        (*handler)(ctx);
        result.ok = ctx.errors.empty();
        result.replies = std::move(ctx.replies);
        result.errors = std::move(ctx.errors);
        if (info->cheat && sender != net::kInvalidPlayer)
            DC_LOG_INFO("sim: player {} ran /{}", sender, line);
    }
    if (sender != net::kInvalidPlayer) {
        for (const std::string& t : result.replies)
            m_impl->chat.push_back({net::ChatKind::Feedback, net::kInvalidPlayer, sender, "", t});
        for (const std::string& t : result.errors)
            m_impl->chat.push_back({net::ChatKind::Error, net::kInvalidPlayer, sender, "", t});
    }
    return result;
}

CommandRegistry& Sim::commands() { return m_impl->commands; }

const PlayerInfo* Sim::findPlayer(std::string_view name) const {
    const auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; };
    for (const PlayerInfo& p : m_impl->players)
        if (p.name.size() == name.size() &&
            std::equal(p.name.begin(), p.name.end(), name.begin(), [&](char a, char b) { return lower(a) == lower(b); }))
            return &p;
    return nullptr;
}

void Sim::teleport(net::PlayerId id, vec3 feet) {
    if (PlayerInfo* p = m_impl->findPlayer(id)) {
        p->move.position = feet;
        p->move.velocity = vec3(0.0f);
        p->move.onGround = false;
        m_impl->fallPeak.erase(id);
    }
}

std::vector<world::ChunkCoord> chunksInRadius(world::ChunkCoord centre, i32 radius) {
    std::vector<world::ChunkCoord> out;
    if (radius < 0)
        return out;
    const i32 r2 = radius * radius;
    for (i32 y = -radius; y <= radius; ++y)
        for (i32 z = -radius; z <= radius; ++z)
            for (i32 x = -radius; x <= radius; ++x)
                if (x * x + y * y + z * z <= r2)
                    out.emplace_back(centre.v + ivec3(x, y, z));
    std::stable_sort(out.begin(), out.end(), [&](const world::ChunkCoord& a, const world::ChunkCoord& b) {
        auto dist2 = [&](const world::ChunkCoord& c) {
            const ivec3 d = c.v - centre.v;
            return d.x * d.x + d.y * d.y + d.z * d.z;
        };
        return dist2(a) < dist2(b);
    });
    return out;
}

} // namespace dc::sim

namespace dc::sim {

// /xp [add] <points> | /xp [add] <levels>L | /xp query: the sender's experience
// (workstream I). Levels are added on top of the current total.
void registerXpCommand(CommandRegistry& registry) {
    registry.add({"xp", "/xp [add] <points> | /xp [add] <levels>L | /xp query", "Give yourself experience", true,
                  {"experience"}},
                 [](CommandContext& ctx) {
                     const PlayerInfo* p = ctx.sim.player(ctx.sender);
                     if (!p) {
                         ctx.error("Only players have experience");
                         return;
                     }
                     auto show = [&](const PlayerInfo& q) {
                         const items::XpLevel l = items::xpLevelOf(q.xp);
                         ctx.reply(std::format("Level {} ({} points)", l.level, q.xp));
                     };
                     std::span<const std::string_view> args = ctx.args;
                     if (!args.empty() && args[0] == "add")
                         args = args.subspan(1);
                     if (args.empty() || args[0] == "query") {
                         show(*p);
                         return;
                     }
                     std::string_view n = args[0];
                     const bool levels = !n.empty() && (n.back() == 'L' || n.back() == 'l');
                     if (levels)
                         n.remove_suffix(1);
                     const std::optional<i32> v = parseInteger(n);
                     if (!v || *v <= 0 || *v > 100000) {
                         ctx.error("Usage: /xp [add] <points> | /xp [add] <levels>L");
                         return;
                     }
                     u32 points = static_cast<u32>(*v);
                     if (levels) {
                         const u32 now = items::xpLevelOf(p->xp).level;
                         points = items::xpForLevel(now + points) - items::xpForLevel(now);
                     }
                     ctx.sim.giveXp(ctx.sender, points);
                     show(*ctx.sim.player(ctx.sender));
                 });
}

// /time set <day|noon|night|midnight|dawn|dusk|ticks> | /time add <ticks> | /time query
// (day/night, workstream G). Uses only the context's Sim, so it is safe in a
// registry shared between Sims.
void registerTimeCommand(CommandRegistry& registry) {
    registry.add({"time", "/time set <day|noon|dusk|night|midnight|dawn|ticks> | /time add <ticks> | /time query",
                  "Change or show the time of day", true, {}},
                 [](CommandContext& ctx) {
                     Sim& sim = ctx.sim;
                     const u32 len = sim.dayLengthTicks();
                     auto show = [&] {
                         const f32 h = world::clockHours(sim.timeOfDay());
                         const auto hh = static_cast<i32>(h);
                         const auto mm = static_cast<i32>((h - static_cast<f32>(hh)) * 60.0f);
                         ctx.reply(std::format("Day {}, {:02}:{:02} (clock {} of {} ticks per day)", sim.dayNumber() + 1,
                                               hh, mm, len ? sim.dayClock() % len : 0u, len));
                     };
                     if (ctx.args.empty() || ctx.args[0] == "query") {
                         show();
                         return;
                     }
                     if (len == 0) {
                         ctx.error("This world has no day/night cycle");
                         return;
                     }
                     if (ctx.args.size() < 2) {
                         ctx.error("Usage: /time set <day|noon|dusk|night|midnight|dawn|ticks> | /time add <ticks>");
                         return;
                     }
                     const std::string_view what = ctx.args[1];
                     if (ctx.args[0] == "set") {
                         f32 t = -1.0f;
                         if (what == "day") t = world::kSunrise + 1.25f * world::kTwilight; // morning, full daylight
                         else if (what == "noon") t = world::kNoon;
                         else if (what == "dusk" || what == "sunset") t = world::kSunset;
                         else if (what == "night") t = world::kSunset + 2.0f * world::kTwilight;
                         else if (what == "midnight") t = world::kMidnight;
                         else if (what == "dawn" || what == "sunrise") t = world::kSunrise;
                         else if (const std::optional<i32> ticks = parseInteger(what); ticks && *ticks >= 0)
                             t = static_cast<f32>(*ticks % static_cast<i32>(len)) / static_cast<f32>(len);
                         if (t < 0.0f) {
                             ctx.error(std::format("Unknown time '{}'", what));
                             return;
                         }
                         sim.setTimeOfDay(t);
                     } else if (ctx.args[0] == "add") {
                         const std::optional<i32> ticks = parseInteger(what);
                         if (!ticks || *ticks < 0) {
                             ctx.error("/time add needs a positive number of ticks");
                             return;
                         }
                         sim.setTimeOfDay(sim.timeOfDay() + static_cast<f32>(*ticks % static_cast<i32>(len)) / static_cast<f32>(len));
                     } else {
                         ctx.error(std::format("Unknown /time action '{}'", ctx.args[0]));
                         return;
                     }
                     show();
                 });
}

u32 Sim::dayClock() const { return m_impl->dayClock; }
u32 Sim::dayLengthTicks() const { return m_impl->dayLength; }
f32 Sim::timeOfDay() const { return world::timeOfDayAt(m_impl->dayClock, m_impl->dayLength); }
f32 Sim::daylight() const { return m_impl->dayLength > 0 ? world::daylightAt(timeOfDay()) : 1.0f; }
u32 Sim::dayNumber() const { return m_impl->dayLength > 0 ? m_impl->dayClock / m_impl->dayLength : 0u; }

void Sim::setTimeOfDay(f32 timeOfDay) {
    const u32 len = m_impl->dayLength;
    if (len == 0)
        return;
    const u32 now = m_impl->dayClock % len;
    const auto target = static_cast<u32>(std::lround(world::wrapTimeOfDay(timeOfDay) * static_cast<f32>(len))) % len;
    m_impl->dayClock += target >= now ? target - now : len - now + target;
}

const items::TraderState* Sim::trader(net::EntityId entity) const {
    auto it = m_impl->traders.find(entity);
    return it == m_impl->traders.end() ? nullptr : &it->second;
}

} // namespace dc::sim
