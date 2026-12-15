#include "sound_events.hpp"

#include <algorithm>

#include "dc/creatures/catalog.hpp"
#include "dc/items/inventory.hpp"

namespace dc::game {

namespace {

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

} // namespace

bool globMatch(std::string_view pattern, std::string_view text) {
    // Iterative wildcard match with backtracking to the last '*'.
    usize p = 0, t = 0;
    usize star = std::string_view::npos, mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = t;
        } else if (p < pattern.size() && pattern[p] == text[t]) {
            ++p;
            ++t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*')
        ++p;
    return p == pattern.size();
}

BlockMaterials BlockMaterials::parse(std::string_view text, u32* badLines) {
    BlockMaterials m;
    u32 bad = 0;
    while (!text.empty()) {
        const usize nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (const usize hash = line.find('#'); hash != std::string_view::npos)
            line = line.substr(0, hash);
        line = trim(line);
        if (line.empty())
            continue;
        const usize eq = line.find('=');
        if (eq == std::string_view::npos) {
            ++bad;
            continue;
        }
        Rule rule;
        rule.material = std::string(trim(line.substr(0, eq)));
        std::string_view rest = line.substr(eq + 1);
        while (!rest.empty()) {
            rest = trim(rest);
            const usize sp = rest.find_first_of(" \t");
            const std::string_view word = rest.substr(0, sp);
            if (!word.empty())
                rule.patterns.emplace_back(word);
            rest = sp == std::string_view::npos ? std::string_view{} : rest.substr(sp);
        }
        const bool spaced = rule.material.find_first_of(" \t") != std::string::npos;
        if (rule.material.empty() || spaced || rule.patterns.empty()) {
            ++bad;
            continue;
        }
        m.m_rules.push_back(std::move(rule));
    }
    if (badLines)
        *badLines = bad;
    return m;
}

std::string_view BlockMaterials::match(std::string_view blockName) const {
    for (const Rule& r : m_rules)
        for (const std::string& p : r.patterns)
            if (globMatch(p, blockName))
                return r.material;
    return {};
}

u16 BlockMaterials::intern(std::string_view material) {
    for (usize i = 0; i < m_materials.size(); ++i)
        if (m_materials[i] == material)
            return static_cast<u16>(i + 1);
    m_materials.emplace_back(material);
    return static_cast<u16>(m_materials.size());
}

void BlockMaterials::resolve(const world::BlockRegistry& registry) {
    m_byBlock.assign(registry.size(), 0);
    for (usize id = 0; id < registry.size(); ++id) {
        const world::BlockInfo& info = registry.info(static_cast<world::BlockId>(id));
        std::string_view mat;
        if (info.fluid == world::Fluid::Water) {
            mat = "water";
        } else if (info.fluid == world::Fluid::Lava) {
            mat = "lava";
        } else {
            const bool family = info.family != world::kAir && info.family < registry.size();
            mat = match(family ? std::string_view(registry.info(info.family).name) : std::string_view(info.name));
        }
        if (!mat.empty())
            m_byBlock[id] = intern(mat);
    }
}

std::string_view BlockMaterials::material(world::BlockId id) const {
    if (id >= m_byBlock.size() || m_byBlock[id] == 0)
        return {};
    return m_materials[m_byBlock[id] - 1u];
}

std::vector<std::string> archetypeNames(const creatures::Catalog& catalog) {
    std::vector<std::string> names;
    names.reserve(catalog.size());
    for (const creatures::ArchetypeDesc& a : catalog.all())
        names.push_back(a.name);
    if (!names.empty())
        names[0].clear(); // kNoArchetype
    return names;
}

std::string_view soundName(const client::SoundEvent& e, const BlockMaterials& materials,
                           std::span<const std::string> archetypes, std::string& out) {
    using K = client::SoundKind;
    out.clear();
    auto withSuffix = [&](std::string_view base, std::string_view suffix) {
        out.append(base);
        if (!suffix.empty()) {
            out.push_back('.');
            out.append(suffix);
        }
    };
    const std::string_view mat = materials.material(e.block);
    std::string_view creature;
    if (e.archetype < archetypes.size())
        creature = archetypes[e.archetype];
    switch (e.kind) {
    case K::BlockBreak: withSuffix("block.break", mat); break;
    case K::BlockPlace: withSuffix("block.place", mat); break;
    case K::BlockHit: withSuffix("block.hit", mat); break;
    case K::Footstep: withSuffix("step", mat); break;
    case K::Land: withSuffix("land", mat); break;
    case K::Splash: withSuffix("splash", mat == "lava" ? "lava" : "water"); break;
    case K::Swim: out.append("swim"); break;
    case K::Swing: out.append("combat.swing"); break;
    case K::MeleeHit: out.append("combat.hit"); break;
    case K::BowDraw: out.append("bow.draw"); break;
    case K::BowShoot: out.append("bow.shoot"); break;
    case K::ArrowHit: out.append("arrow.hit"); break;
    case K::PlayerHurt: out.append("player.hurt"); break;
    case K::PlayerDeath: out.append("player.death"); break;
    case K::CreatureIdle: withSuffix("creature.idle", creature); break;
    case K::CreatureHurt: withSuffix("creature.hurt", creature); break;
    case K::CreatureDeath: withSuffix("creature.death", creature); break;
    case K::ItemPickup: out.append("item.pickup"); break;
    case K::ItemDrop: out.append("item.drop"); break;
    case K::Eat: out.append("eat"); break;
    case K::ContainerOpen: out.append("container.open"); break;
    case K::ContainerClose: out.append("container.close"); break;
    case K::ToolBreak: out.append("tool.break"); break;
    case K::Drink: out.append("potion.drink"); break;
    case K::PotionSplash: out.append("potion.splash"); break;
    case K::ShieldBlock: out.append("shield.block"); break;
    }
    return out;
}

bool ownBodySound(const client::SoundEvent& e) {
    if (e.local == client::kNoLocalPlayer)
        return false;
    using K = client::SoundKind;
    switch (e.kind) {
    case K::PlayerHurt:
    case K::PlayerDeath:
    case K::Eat:
    case K::Drink:
    case K::ItemPickup:
    case K::ItemDrop:
    case K::ToolBreak:
    case K::BowDraw:
    case K::Swing:
        return true;
    default:
        return false;
    }
}

audio::SoundRequest toRequest(const client::SoundEvent& e, std::string_view name, u32 localPlayers) {
    audio::SoundRequest r;
    r.name = name;
    if (!(ownBodySound(e) && localPlayers == 1))
        r.position = e.position;
    if (e.kind == client::SoundKind::Footstep && e.local != client::kNoLocalPlayer)
        r.volume = kLocalFootstepVolume;
    return r;
}

std::string_view uiSoundName(UiSound s) {
    switch (s) {
    case UiSound::Click: return "ui.click";
    case UiSound::Hover: return "ui.hover";
    case UiSound::Open: return "ui.open";
    case UiSound::Close: return "ui.close";
    case UiSound::Craft: return "ui.craft";
    case UiSound::Error: return "ui.error";
    }
    return "ui.click";
}

void SoundingInventoryAccess::requestCraft(u32 local, items::RecipeId recipe, u8 times) {
    m_inner.requestCraft(local, recipe, times);
    bool can = true;
    if (m_content && recipe < m_content->recipes.size()) {
        const net::InventorySnapshot* snap = m_inner.inventory(local);
        items::Inventory inv;
        if (snap)
            for (u32 i = 0; i < items::kTotalSlots && i < snap->slots.size(); ++i)
                inv.setSlot(i, {snap->slots[i].item, snap->slots[i].count, snap->slots[i].instance,
                                snap->slots[i].wear});
        const items::Recipe& rec = m_content->recipes.get(recipe);
        can = !rec.smelting && inv.canCraft(m_content->items, rec);
    }
    m_queue.push_back(can ? UiSound::Craft : UiSound::Error);
}

void SoundingInventoryAccess::requestMoveSlot(u32 local, u8 from, u8 to, u8 count) {
    m_inner.requestMoveSlot(local, from, to, count);
    m_queue.push_back(UiSound::Click);
}

void ScreenSounds::update(std::span<const bool> open, std::vector<UiSound>& queue) {
    if (m_wasOpen.size() < open.size())
        m_wasOpen.resize(open.size(), false);
    for (usize i = 0; i < open.size(); ++i) {
        if (open[i] != m_wasOpen[i])
            queue.push_back(open[i] ? UiSound::Open : UiSound::Close);
        m_wasOpen[i] = open[i];
    }
}

} // namespace dc::game
