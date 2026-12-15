#include "progress_tracker.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace dc::sim {
namespace {

// Moves whole centimetres from a metre accumulator into a stat.
void flush(items::PlayerStats& stats, std::string_view key, f32& metres) {
    if (metres < 0.01f)
        return;
    const u64 cm = static_cast<u64>(metres * 100.0f);
    stats.add(key, cm);
    metres -= static_cast<f32>(cm) / 100.0f;
}

std::string_view verbFor(items::AdvancementFrame f) {
    switch (f) {
    case items::AdvancementFrame::Goal: return "has reached the goal";
    case items::AdvancementFrame::Challenge: return "has completed the challenge";
    case items::AdvancementFrame::Task: break;
    }
    return "has made the advancement";
}

} // namespace

ProgressTracker::ProgressTracker(const SimConfig& config, const world::BlockRegistry& registry, Say say)
    : m_config(config), m_registry(registry), m_say(std::move(say)) {}

std::string_view ProgressTracker::itemName(items::ItemId item) const {
    if (!m_config.content || !m_config.content->items.valid(item))
        return {};
    return m_config.content->items.info(item).name;
}

std::string_view ProgressTracker::blockName(world::BlockId block) const {
    if (block >= m_registry.size())
        return {};
    const world::BlockId family = m_registry.info(block).family;
    return m_registry.info(family < m_registry.size() ? family : block).name;
}

void ProgressTracker::join(PlayerInfo& p, const items::SavedProgress* saved) {
    if (saved) {
        p.mode = saved->mode;
        p.stats = saved->stats;
        p.advancements = saved->advancements;
    } else {
        p.mode = m_config.hardcore && m_config.gameMode == world::GameMode::Creative ? world::GameMode::Survival
                                                                                     : m_config.gameMode;
    }
    Per& s = per(p.id);
    s = Per{};
    for (const items::ItemStack& st : p.inventory.slots())
        if (!st.empty())
            s.carried[st.item] += st.count;
}

void ProgressTracker::leave(net::PlayerId player) {
    m_per.erase(player);
}

items::SavedProgress ProgressTracker::saved(const PlayerInfo& p) const {
    items::SavedProgress sp;
    sp.name = p.name;
    sp.mode = p.mode;
    sp.stats = p.stats;
    sp.advancements = p.advancements;
    return sp;
}

void ProgressTracker::moved(PlayerInfo& p, const world::MoveState& before, const world::MoveInput& in, bool inFluid) {
    Per& s = per(p.id);
    const vec3 d = p.move.position - before.position;
    const f32 horizontal = std::sqrt(d.x * d.x + d.z * d.z);
    const f32 total = glm::length(d);
    if (total < 1e-4f)
        return;
    if (in.noclip || in.fly) {
        s.fly += total;
    } else if (inFluid) {
        s.swim += total;
    } else if (p.move.onLadder) {
        s.climb += std::max(0.0f, d.y);
    } else {
        (in.sprint ? s.sprint : s.walk) += horizontal;
        if (d.y < 0.0f && !p.move.onGround)
            s.fall += -d.y;
    }
    if (before.onGround && !p.move.onGround && in.jump && p.move.velocity.y > 0.0f && !in.fly && !inFluid)
        p.stats.add("jumps");
}

void ProgressTracker::inventoryChanged(PlayerInfo& p) {
    if (!m_config.content)
        return;
    Per& s = per(p.id);
    std::unordered_map<items::ItemId, u32> now;
    for (const items::ItemStack& st : p.inventory.slots())
        if (!st.empty())
            now[st.item] += st.count;
    for (const auto& [item, count] : now) {
        auto it = s.carried.find(item);
        const u32 had = it == s.carried.end() ? 0u : it->second;
        if (count > had) {
            m_key = std::format("obtained.{}", itemName(item));
            p.stats.add(m_key, count - had);
        }
    }
    s.carried = std::move(now);
}

void ProgressTracker::blockBroken(PlayerInfo& p, world::BlockId block) {
    m_key = std::format("mined.{}", blockName(block));
    p.stats.add(m_key);
}

void ProgressTracker::blockPlaced(PlayerInfo& p, world::BlockId block) {
    m_key = std::format("placed.{}", blockName(block));
    p.stats.add(m_key);
}

void ProgressTracker::crafted(PlayerInfo& p, items::ItemId item, u32 count) {
    m_key = std::format("crafted.{}", itemName(item));
    p.stats.add(m_key, count);
}

void ProgressTracker::hurt(PlayerInfo& p, u16 amount) {
    p.stats.add("damage_taken", amount);
}

void ProgressTracker::died(PlayerInfo& p, std::string_view cause) {
    p.stats.add("deaths");
    m_key = std::format("killed_by.{}", cause);
    p.stats.add(m_key);
    p.stats.set("time_since_death", 0);
}

void ProgressTracker::wantStats(net::PlayerId player) {
    per(player).wantStats = true;
}

void ProgressTracker::tick(std::span<PlayerInfo> players, net::Tick now, const worldgen::Generator& generator) {
    for (PlayerInfo& p : players) {
        Per& s = per(p.id);
        p.stats.add("play_time");
        p.stats.add("time_since_death");
        flush(p.stats, "walk_cm", s.walk);
        flush(p.stats, "sprint_cm", s.sprint);
        flush(p.stats, "swim_cm", s.swim);
        flush(p.stats, "fly_cm", s.fly);
        flush(p.stats, "climb_cm", s.climb);
        flush(p.stats, "fall_cm", s.fall);
        if (p.mode == world::GameMode::Spectator)
            continue; // spectators explore for free: no depth, biomes or advancements
        if (p.move.position.y < 0.0f)
            p.stats.raise("max_depth", static_cast<u64>(-p.move.position.y));
        // Staggered per player so a full server spreads the work.
        if ((now + p.id) % 20 == 0 && p.move.position.y > -8.0f) {
            const worldgen::Biome b = generator.biomeAt(static_cast<i32>(std::floor(p.move.position.x)),
                                                        static_cast<i32>(std::floor(p.move.position.z)));
            m_key = std::format("visited.{}", worldgen::toString(b));
            if (p.stats.get(m_key) == 0)
                p.stats.set(m_key, 1);
        }
        if ((now + p.id) % kCheckTicks == 0)
            checkNow(p);
    }
}

void ProgressTracker::checkNow(PlayerInfo& p) {
    if (!m_config.advancements || p.mode == world::GameMode::Spectator)
        return;
    for (const items::Advancement* a : m_config.advancements->newlyEarned(p.stats, p.advancements))
        award(p, *a);
}

void ProgressTracker::award(PlayerInfo& p, const items::Advancement& a) {
    p.advancements.push_back(a.name);
    per(p.id).advancementsDirty = true;
    if (m_config.rules.announceAdvancements && m_say)
        m_say({net::ChatKind::System, net::kInvalidPlayer, net::kInvalidPlayer, "",
               std::format("{} {} [{}]", p.name, verbFor(a.frame), a.title)});
}

bool ProgressTracker::grant(PlayerInfo& p, std::string_view name) {
    if (!m_config.advancements)
        return false;
    const items::Advancement* a = m_config.advancements->find(name);
    if (!a || std::find(p.advancements.begin(), p.advancements.end(), name) != p.advancements.end())
        return false;
    if (!a->parent.empty() && std::find(p.advancements.begin(), p.advancements.end(), a->parent) == p.advancements.end())
        return false;
    award(p, *a);
    return true;
}

bool ProgressTracker::revoke(PlayerInfo& p, std::string_view name) {
    auto it = std::find(p.advancements.begin(), p.advancements.end(), name);
    if (it == p.advancements.end())
        return false;
    p.advancements.erase(it);
    // Children can't stay earned without their parent.
    if (m_config.advancements) {
        bool removed = true;
        while (removed) {
            removed = false;
            for (auto i = p.advancements.begin(); i != p.advancements.end(); ++i) {
                const items::Advancement* a = m_config.advancements->find(*i);
                if (a && !a->parent.empty() &&
                    std::find(p.advancements.begin(), p.advancements.end(), a->parent) == p.advancements.end()) {
                    p.advancements.erase(i);
                    removed = true;
                    break;
                }
            }
        }
    }
    per(p.id).advancementsDirty = true;
    return true;
}

void ProgressTracker::appendSnapshots(std::span<const PlayerInfo> players, net::Tick now,
                                      std::vector<net::ProgressSnapshot>& out) {
    for (const PlayerInfo& p : players) {
        Per& s = per(p.id);
        const bool stats = s.wantStats && (!s.statsSent || now - s.statsSentAt >= kStatsIntervalTicks);
        if (!s.advancementsDirty && !stats)
            continue;
        net::ProgressSnapshot snap;
        snap.player = p.id;
        if (s.advancementsDirty) {
            snap.hasAdvancements = true;
            snap.advancements = p.advancements;
            s.advancementsDirty = false;
        }
        if (stats) {
            snap.hasStats = true;
            snap.stats.reserve(p.stats.values().size());
            for (const auto& [key, value] : p.stats.values())
                snap.stats.push_back({key, value});
            s.wantStats = false;
            s.statsSent = true;
            s.statsSentAt = now;
        }
        out.push_back(std::move(snap));
    }
}

} // namespace dc::sim
