#include "structure_sim.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <tuple>

#include "dc/core/hash.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"
#include "dc/items/enchant.hpp"

namespace dc::sim {

namespace {

constexpr u64 kSaltLoot = 0x4C6F6F7443686573ull; // "LootChes"
constexpr f32 kFirstDelaySeconds = 2.0f;         // after a spawner first wakes up

bool parseInt(std::string_view s, i32& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> out;
    usize i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r'))
            ++i;
        const usize start = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r')
            ++i;
        if (i > start)
            out.push_back(line.substr(start, i - start));
    }
    return out;
}

constexpr u32 kLootBookshelves = 15; // loot books roll like a full enchanting table

f32 unit(u64& rng) {
    rng = mix64(rng + 0x9E3779B97F4A7C15ull);
    return static_cast<f32>(rng >> 40) * (1.0f / 16777216.0f);
}

} // namespace

void rollLoot(const items::Content& content, const items::LootTable& table, u64& rng, ChestSlots& slots) {
    for (const items::LootDrop& drop : table.drops) {
        if (unit(rng) >= drop.chance)
            continue;
        const u32 span = static_cast<u32>(drop.max) - drop.min + 1u;
        u32 n = drop.min + static_cast<u32>(unit(rng) * static_cast<f32>(span));
        n = std::min<u32>(n, drop.max);
        const u32 stack = std::max<u32>(1u, content.items.maxStack(drop.item));
        while (n > 0) {
            const u32 take = std::min(n, stack);
            n -= take;
            u32 free = 0;
            for (const items::ItemStack& s : slots)
                free += s.empty() ? 1u : 0u;
            if (free == 0)
                return;
            u32 pick = std::min(free - 1u, static_cast<u32>(unit(rng) * static_cast<f32>(free)));
            for (items::ItemStack& s : slots) {
                if (!s.empty())
                    continue;
                if (pick-- == 0) {
                    s = items::ItemStack{drop.item, static_cast<u16>(take), 0};
                    // An enchanted book in a chest carries a random enchantment,
                    // as if a plain book took one of a full table's offers.
                    if (drop.item == content.enchantedBook && content.book != items::kNoItem) {
                        const u32 seed = static_cast<u32>(mix64(rng) >> 32);
                        const u32 offer = std::min(items::kEnchantOffers - 1u, static_cast<u32>(unit(rng) * 3.0f));
                        const items::ItemStack made = items::applyEnchantOffer(
                            content, items::ItemStack{content.book, 1, 0}, kLootBookshelves, seed, offer);
                        if (!made.empty())
                            s = made;
                    }
                    break;
                }
            }
        }
    }
}

std::string encodeFilledChests(std::span<const ivec3> voxels) {
    std::vector<ivec3> sorted(voxels.begin(), voxels.end());
    std::sort(sorted.begin(), sorted.end(),
              [](ivec3 a, ivec3 b) { return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z); });
    std::string out = "dcstructures 1\n";
    for (const ivec3& v : sorted)
        out += "filled " + std::to_string(v.x) + ' ' + std::to_string(v.y) + ' ' + std::to_string(v.z) + '\n';
    return out;
}

std::vector<ivec3> decodeFilledChests(std::string_view text) {
    std::vector<ivec3> out;
    while (!text.empty()) {
        const usize nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        const std::vector<std::string_view> w = words(line);
        ivec3 v{0};
        if (w.size() == 4 && w[0] == "filled" && parseInt(w[1], v.x) && parseInt(w[2], v.y) && parseInt(w[3], v.z))
            out.push_back(v);
    }
    return out;
}

StructureSim::StructureSim(const SimConfig& config, const world::BlockRegistry& registry, const world::World& world,
                           creatures::CreatureSystem& creatures)
    : m_config(config), m_registry(registry), m_world(world), m_creatures(creatures) {
    m_rng = mix64(config.seed.value ^ 0x5350574E52ull);
    for (const SpawnerRule& r : config.spawners) {
        if (r.block >= registry.size())
            continue;
        const std::optional<creatures::ArchetypeId> a = creatures.catalog().find(r.creature);
        if (!a) {
            DC_LOG_WARN("sim: spawner {} names unknown creature '{}'", registry.info(r.block).name, r.creature);
            continue;
        }
        if (m_rules.size() <= r.block)
            m_rules.resize(static_cast<usize>(r.block) + 1);
        m_rules[r.block] = {*a, true};
    }
    for (usize b = 0; b < registry.size(); ++b)
        m_maxEmission = std::max(m_maxEmission, registry.info(static_cast<world::BlockId>(b)).lightEmission);
}

void StructureSim::fillGeneratedChests(const worldgen::Generator& generator, world::ChunkCoord chunk,
                                       const std::function<bool(ivec3)>& exists, std::vector<SavedChest>& out) {
    if (!m_config.generatedChests || !m_config.content)
        return;
    const items::Content& content = *m_config.content;
    m_scratch.clear();
    m_config.generatedChests(generator, chunk, m_scratch);
    for (const GeneratedChest& g : m_scratch) {
        if (!(world::chunkOf(g.voxel) == chunk) || m_filled.contains(g.voxel) || exists(g.voxel))
            continue;
        if (!content.isStorage(m_world.getBlock(g.voxel)))
            continue;
        m_filled.insert(g.voxel);
        const items::LootTable* table = content.lootFor(g.loot);
        if (!table) {
            DC_LOG_WARN("sim: no [loot {}] table for the chest at {} {} {}", g.loot, g.voxel.x, g.voxel.y, g.voxel.z);
            continue;
        }
        // Seeded by the world and the voxel, so the same world rolls the same loot.
        u64 rng = generator.hashAt(g.voxel, kSaltLoot);
        SavedChest chest{g.voxel, {}};
        rollLoot(content, *table, rng, chest.slots);
        out.push_back(chest);
    }
}

void StructureSim::onChunkLoaded(world::ChunkCoord c) {
    if (m_rules.empty())
        return;
    const world::ChunkData* chunk = m_world.findChunk(c);
    if (!chunk)
        return;
    auto isSpawner = [&](world::BlockId b) { return b < m_rules.size() && m_rules[b].valid; };
    if (chunk->isUniform() && !isSpawner(chunk->get(0u)))
        return;
    m_dense.resize(world::kChunkVolume);
    chunk->copyTo(m_dense);
    const ivec3 o = c.origin();
    for (u32 i = 0; i < world::kChunkVolume; ++i) {
        const world::BlockId b = m_dense[i];
        if (!isSpawner(b))
            continue;
        const ivec3 v = o + ivec3(static_cast<i32>(i % world::kChunkSize),
                                  static_cast<i32>(i / (world::kChunkSize * world::kChunkSize)),
                                  static_cast<i32>((i / world::kChunkSize) % world::kChunkSize));
        m_spawners[v] = Spawner{b, m_rules[b].archetype, kFirstDelaySeconds};
    }
}

void StructureSim::onChunkUnloaded(world::ChunkCoord c) {
    std::erase_if(m_spawners, [&](const auto& kv) { return world::chunkOf(kv.first) == c; });
}

std::vector<ivec3> StructureSim::filled() const { return {m_filled.begin(), m_filled.end()}; }

void StructureSim::setFilled(std::span<const ivec3> voxels) { m_filled.insert(voxels.begin(), voxels.end()); }

f32 StructureSim::rand01() { return unit(m_rng); }

f32 StructureSim::nextDelay() {
    const SpawnerParams& sp = m_config.spawner;
    return sp.minDelaySeconds + rand01() * std::max(0.0f, sp.maxDelaySeconds - sp.minDelaySeconds);
}

bool StructureSim::active() const {
    if (m_config.difficulty == world::Difficulty::Peaceful || !m_config.rules.doMobSpawning)
        return false;
    return m_creatures.spawnCaps()[static_cast<usize>(creatures::SpawnCategory::Monster)] > 0 ||
           !m_config.spawnCreatures; // tests that turn natural spawning off still run spawners
}

u8 StructureSim::approxBlockLight(ivec3 v, u8 above) const {
    if (m_maxEmission <= above)
        return 0;
    // Only blocks closer than emission - above can light v past `above`.
    const i32 r = static_cast<i32>(m_maxEmission) - static_cast<i32>(above) - 1;
    i32 best = above;
    for (i32 dy = -r; dy <= r; ++dy)
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx) {
                const i32 d = std::abs(dx) + std::abs(dy) + std::abs(dz);
                if (static_cast<i32>(m_maxEmission) - d <= best)
                    continue;
                const ivec3 p = v + ivec3(dx, dy, dz);
                if (!m_world.hasChunk(world::chunkOf(p)))
                    continue;
                const i32 e = m_registry.info(m_world.getBlock(p)).lightEmission;
                best = std::max(best, e - d);
            }
    return best > above ? static_cast<u8>(best) : u8{0};
}

void StructureSim::burst(ivec3 at, Spawner& s) {
    const SpawnerParams& sp = m_config.spawner;
    const creatures::ArchetypeDesc& desc = m_creatures.catalog().get(s.archetype);
    m_targets.clear();
    m_creatures.query(vec3(at) + vec3(0.5f), sp.nearbyRadius, m_targets);
    u32 nearby = 0;
    for (const creatures::Target& t : m_targets)
        nearby += t.archetype == s.archetype ? 1u : 0u;
    if (nearby >= sp.maxNearby)
        return;
    const u32 want = std::min<u32>(1u + static_cast<u32>(rand01() * static_cast<f32>(sp.maxPerBurst)),
                                   std::min(sp.maxPerBurst, sp.maxNearby - nearby));
    const i32 tall = std::max(1, static_cast<i32>(std::ceil(desc.height - 0.01f)));
    u32 made = 0;
    for (u32 attempt = 0; attempt < want * 4 && made < want; ++attempt) {
        const i32 range = std::max(1, sp.spawnRange);
        const ivec3 p = at + ivec3(static_cast<i32>(rand01() * static_cast<f32>(2 * range + 1)) - range,
                                   static_cast<i32>(rand01() * 3.0f) - 1,
                                   static_cast<i32>(rand01() * static_cast<f32>(2 * range + 1)) - range);
        if (!m_world.hasChunk(world::chunkOf(p - ivec3(0, 1, 0))) || !m_world.hasChunk(world::chunkOf(p + ivec3(0, tall, 0))))
            continue;
        if (!m_registry.info(m_world.getBlock(p - ivec3(0, 1, 0))).solid)
            continue;
        bool free = true;
        for (i32 y = 0; y < tall && free; ++y) {
            const world::BlockInfo& info = m_registry.info(m_world.getBlock(p + ivec3(0, y, 0)));
            free = !info.solid && info.fluid == world::Fluid::None;
        }
        if (!free || approxBlockLight(p, sp.maxLight) > sp.maxLight)
            continue;
        m_creatures.spawn(s.archetype, vec3(p) + vec3(0.5f, 0.0f, 0.5f));
        ++made;
    }
}

void StructureSim::tick(f32 dt, std::span<const PlayerInfo> players) {
    if (m_spawners.empty())
        return;
    DC_PROFILE_ZONE();
    const bool on = active();
    const f32 r2 = m_config.spawner.activationRadius * m_config.spawner.activationRadius;
    for (auto it = m_spawners.begin(); it != m_spawners.end();) {
        const ivec3 v = it->first;
        Spawner& s = it->second;
        if (!m_world.hasChunk(world::chunkOf(v)) || m_world.getBlock(v) != s.block) {
            it = m_spawners.erase(it); // broken (or replaced)
            continue;
        }
        ++it;
        if (!on)
            continue;
        const vec3 centre = vec3(v) + vec3(0.5f);
        const bool near = std::any_of(players.begin(), players.end(), [&](const PlayerInfo& p) {
            const vec3 d = p.move.position - centre;
            return glm::dot(d, d) <= r2;
        });
        if (!near)
            continue;
        s.delay -= dt;
        if (s.delay > 0.0f)
            continue;
        s.delay = nextDelay();
        burst(v, s);
    }
}

} // namespace dc::sim
