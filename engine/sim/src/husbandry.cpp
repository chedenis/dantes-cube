// Server-side animal husbandry: using items on creatures, eggs, saving (see husbandry.hpp).

#include "husbandry.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>

#include "dc/core/hash.hpp"
#include "dc/items/tools.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/raycast.hpp"
#include "combat.hpp"

namespace dc::sim {
namespace {

constexpr f32 kUseReach = 5.0f;     // metres from the eye to the creature's box
constexpr f32 kUseSlack = 0.15f;    // boxes a little fatter, as for melee
constexpr f32 kDropPop = 2.5f;      // m/s upward pop of wool and eggs
constexpr f32 kDropPickupDelay = 0.4f;

vec3 eyeOf(const PlayerInfo& p) {
    const world::PlayerShape shape;
    const f32 eyeHeight =
        p.move.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
    return p.move.position + vec3(0.0f, eyeHeight, 0.0f);
}

} // namespace

Husbandry::Husbandry(const SimConfig& config, creatures::CreatureSystem& creatures, Hooks hooks, u64 seed)
    : m_config(config), m_creatures(creatures), m_hooks(std::move(hooks)), m_rng(mix64(seed ^ 0x5EEDB4EEull)) {}

u64 Husbandry::ownerKey(std::string_view name) {
    // FNV-1a, finished with mix64; never 0 (0 = wild).
    u64 h = 0xCBF29CE484222325ull;
    for (char ch : name)
        h = (h ^ static_cast<u8>(ch)) * 0x100000001B3ull;
    h = mix64(h);
    return h == 0 ? 1 : h;
}

std::string_view Husbandry::heldName(const PlayerInfo& p) const {
    if (!m_config.content)
        return {};
    const items::ItemStack& held = p.inventory.slot(p.selectedSlot);
    if (held.empty() || !m_config.content->items.valid(held.item))
        return {};
    return m_config.content->items.info(held.item).name;
}

Husbandry::PerPlayer& Husbandry::per(net::PlayerId id) {
    for (PerPlayer& p : m_players)
        if (p.id == id)
            return p;
    m_players.push_back({id, false, false});
    return m_players.back();
}

void Husbandry::forget(net::PlayerId id) {
    std::erase_if(m_players, [id](const PerPlayer& p) { return p.id == id; });
}

u16 Husbandry::roll(u16 lo, u16 hi) {
    m_rng = mix64(m_rng + 0x9E3779B97F4A7C15ull);
    if (hi <= lo)
        return lo;
    return static_cast<u16>(lo + m_rng % (u64{hi} - lo + 1));
}

net::EntityId Husbandry::aimed(const PlayerInfo& p, f32 yaw) {
    const vec3 eye = eyeOf(p);
    const vec3 dir = Combat::lookDir(yaw, p.pitch);
    m_creatures.query(eye + dir * (kUseReach * 0.5f), kUseReach * 0.5f + 1.0f, m_targets);
    net::EntityId best = net::kInvalidEntity;
    f32 bestT = std::numeric_limits<f32>::max();
    for (const creatures::Target& t : m_targets) {
        const f32 d = Combat::rayBox(eye, dir, t.min - vec3(kUseSlack), t.max + vec3(kUseSlack));
        if (d < 0.0f || d > kUseReach || d >= bestT)
            continue;
        bestT = d;
        best = t.id;
    }
    if (best == net::kInvalidEntity || !m_hooks.solid)
        return best;
    // A block in between hides it.
    auto hit = world::raycastVoxels(world::Ray{eye, dir}, bestT, [this](ivec3 v) { return m_hooks.solid(v); },
                                    [](ivec3) { return world::kAir; });
    return hit ? net::kInvalidEntity : best;
}

void Husbandry::consumeOne(PlayerInfo& p) {
    if (p.inventory.takeOne(p.selectedSlot) && m_hooks.inventoryChanged)
        m_hooks.inventoryChanged(p.id);
}

void Husbandry::giveOrDrop(PlayerInfo& p, items::ItemStack stack) {
    if (!m_config.content || stack.empty())
        return;
    const u32 left = p.inventory.add(m_config.content->items, stack);
    if (left > 0 && m_hooks.spawnDropped) {
        stack.count = static_cast<u16>(left);
        m_hooks.spawnDropped(p.move.position + vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f), stack, 0.0f);
    }
    if (m_hooks.inventoryChanged)
        m_hooks.inventoryChanged(p.id);
}

bool Husbandry::interact(PlayerInfo& p, net::EntityId target) {
    const std::optional<creatures::CreatureInfo> info = m_creatures.info(target);
    if (!info)
        return false;
    const creatures::ArchetypeDesc& a = m_creatures.catalog().get(info->state.archetype);
    const creatures::Husbandry& h = a.husbandry;
    const std::string_view held = heldName(p);
    const items::ItemDesc* heldDesc =
        held.empty() ? nullptr : &m_config.content->items.info(p.inventory.slot(p.selectedSlot).item);
    const u64 key = ownerKey(p.name);

    // Shears: the fleece falls off as cloth of its colour.
    if (heldDesc && heldDesc->tool.type == items::ToolType::Shears && !h.shearItems.empty()) {
        const std::optional<u8> colour = m_creatures.shear(target);
        if (!colour)
            return false;
        const std::string& name = h.shearItems[*colour < h.shearItems.size() ? *colour : 0];
        if (const std::optional<items::ItemId> item = m_config.content->items.find(name); item && m_hooks.spawnDropped)
            m_hooks.spawnDropped(info->state.position + vec3(0.0f, a.height, 0.0f),
                                 vec3(0.0f, kDropPop, 0.0f), items::ItemStack{*item, roll(1, 3)}, kDropPickupDelay);
        items::ItemStack tool = p.inventory.slot(p.selectedSlot);
        const bool broke = items::addWear(*m_config.content, tool);
        p.inventory.setSlot(p.selectedSlot, broke ? items::ItemStack{} : tool);
        if (m_hooks.inventoryChanged)
            m_hooks.inventoryChanged(p.id);
        return true;
    }
    // An empty bucket fills with milk.
    if (!held.empty() && m_creatures.milkable(target, held)) {
        const std::optional<items::ItemId> milk = m_config.content->items.find(h.milkInto);
        if (!milk)
            return false;
        consumeOne(p);
        giveOrDrop(p, items::ItemStack{*milk, 1});
        return true;
    }
    // A dye colours it.
    if (!held.empty() && m_creatures.dye(target, held)) {
        consumeOne(p);
        return true;
    }
    // Food: breed, grow, tame, heal.
    if (!held.empty()) {
        creatures::Observer feeder(p.id, p.entity, p.move.position, key, held);
        const creatures::FeedResult r = m_creatures.feed(target, held, feeder);
        if (r != creatures::FeedResult::Refused) {
            consumeOne(p);
            noteFed(p, target, r);
            return true;
        }
    }
    // Anything else: the owner's pet sits or stands.
    return m_creatures.toggleSitting(target, key).has_value();
}

void Husbandry::noteFed(const PlayerInfo& p, net::EntityId target, creatures::FeedResult r) {
    if (!m_hooks.stat)
        return;
    if (r == creatures::FeedResult::Tamed) {
        m_hooks.stat(p.id, "tamed");
        return;
    }
    if (r != creatures::FeedResult::InLove)
        return;
    const std::optional<creatures::CreatureInfo> info = m_creatures.info(target);
    if (!info)
        return;
    const auto kind = static_cast<creatures::ArchetypeId>(info->state.archetype);
    PerPlayer& pp = per(p.id);
    const u64 window = static_cast<u64>(kPairSeconds * static_cast<f32>(m_config.tickRateHz));
    if (pp.lover != net::kInvalidEntity && pp.lover != target && pp.loverKind == kind && m_tick - pp.loverTick <= window) {
        m_hooks.stat(p.id, "bred"); // a pair: they find each other and make a baby
        pp.lover = net::kInvalidEntity;
        return;
    }
    pp.lover = target;
    pp.loverKind = kind;
    pp.loverTick = m_tick;
}

bool Husbandry::command(PlayerInfo& p, f32 yaw, const net::PlayerCommand& c) {
    PerPlayer& pp = per(p.id);
    const bool pressed = c.use && !pp.usePrev;
    pp.usePrev = c.use;
    if (!c.use)
        pp.spent = false;
    if (pressed && m_config.content) {
        const net::EntityId target = aimed(p, yaw);
        if (target != net::kInvalidEntity && interact(p, target))
            pp.spent = true;
    }
    return pp.spent;
}

void Husbandry::tick() {
    ++m_tick;
    m_laid.clear();
    m_creatures.drainLaid(m_laid);
    if (!m_config.content || !m_hooks.spawnDropped)
        return;
    for (const creatures::Laid& l : m_laid) {
        const creatures::ArchetypeDesc& a = m_creatures.catalog().get(l.archetype);
        if (const std::optional<items::ItemId> item = m_config.content->items.find(a.husbandry.layItem))
            m_hooks.spawnDropped(l.position, vec3(0.0f, 1.0f, 0.0f), items::ItemStack{*item, 1}, kDropPickupDelay);
    }
}

// ---- Save file -----------------------------------------------------------------
// "# dc kept creatures v1", then one line per creature:
//   <archetype> <variant> <x> <y> <z> <yaw> <health> <age> <owner hex> <sitting 0/1> <sheared> <cooldown> <lay>

std::string Husbandry::encode(std::span<const creatures::SavedCreature> list) {
    std::string out = "# dc kept creatures v1\n";
    for (const creatures::SavedCreature& c : list)
        out += std::format("{} {} {} {} {} {} {} {} {:x} {} {} {} {}\n", c.archetype, c.variant, c.position.x,
                           c.position.y, c.position.z, c.yaw, c.health, std::min(c.ageSeconds, 1.0e9f), c.ownerKey,
                           c.sitting ? 1 : 0, c.shearedSeconds, c.breedCooldown, c.layTimer);
    return out;
}

std::vector<creatures::SavedCreature> Husbandry::decode(std::string_view text, std::vector<std::string>* warnings) {
    std::vector<creatures::SavedCreature> out;
    usize lineNo = 0;
    while (!text.empty()) {
        const usize nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        ++lineNo;
        if (line.empty() || line.front() == '#')
            continue;
        std::vector<std::string_view> f;
        while (!line.empty()) {
            const usize sp = line.find(' ');
            if (sp != 0)
                f.push_back(line.substr(0, sp));
            line = sp == std::string_view::npos ? std::string_view{} : line.substr(sp + 1);
        }
        auto num = [](std::string_view s, auto& v, int base = 10) {
            if constexpr (std::is_floating_point_v<std::remove_reference_t<decltype(v)>>) {
                (void)base;
                return std::from_chars(s.data(), s.data() + s.size(), v).ec == std::errc{};
            } else {
                return std::from_chars(s.data(), s.data() + s.size(), v, base).ec == std::errc{};
            }
        };
        creatures::SavedCreature c;
        u32 variant = 0, sitting = 0, health = 0;
        bool ok = f.size() == 13;
        if (ok) {
            c.archetype = std::string(f[0]);
            ok = num(f[1], variant) && num(f[2], c.position.x) && num(f[3], c.position.y) && num(f[4], c.position.z) &&
                 num(f[5], c.yaw) && num(f[6], health) && num(f[7], c.ageSeconds) && num(f[8], c.ownerKey, 16) &&
                 num(f[9], sitting) && num(f[10], c.shearedSeconds) && num(f[11], c.breedCooldown) &&
                 num(f[12], c.layTimer);
        }
        if (!ok || !std::isfinite(c.position.x) || !std::isfinite(c.position.y) || !std::isfinite(c.position.z)) {
            if (warnings)
                warnings->push_back(std::format("line {}: bad creature", lineNo));
            continue;
        }
        c.variant = static_cast<u8>(std::min<u32>(variant, 255));
        c.health = static_cast<u16>(std::min<u32>(health, 0xFFFF));
        c.sitting = sitting != 0;
        out.push_back(std::move(c));
    }
    return out;
}

} // namespace dc::sim
