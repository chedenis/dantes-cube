#include "entity_view.hpp"

#include <algorithm>
#include <cmath>

#include "dc/core/profile.hpp"
#include "dc/core/hash.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/world/rules.hpp"
#include "figures.hpp"

#include <glm/gtc/quaternion.hpp>
#include <string_view>

namespace dc::client {

u32 EntityView::blockColor(const world::BlockRegistry& registry, world::BlockId block) {
    using creatures::rgba;
    if (block == world::kInvalidBlock || block >= registry.size())
        return rgba(214, 196, 160); // non-block items: a neutral parcel
    const std::string_view name = registry.info(block).name;
    struct Known {
        std::string_view key;
        u32 color;
    };
    static constexpr Known kKnown[] = {
        {"grass", rgba(112, 176, 72)},  {"dirt", rgba(134, 96, 64)},     {"sand", rgba(226, 210, 150)},
        {"stone", rgba(128, 128, 132)}, {"cobble", rgba(112, 112, 116)}, {"log", rgba(120, 88, 52)},
        {"planks", rgba(186, 146, 92)}, {"leaves", rgba(80, 150, 60)},   {"needles", rgba(56, 110, 70)},
        {"gravel", rgba(140, 132, 128)}, {"clay", rgba(160, 166, 180)},  {"coal", rgba(50, 50, 54)},
        {"iron", rgba(200, 170, 150)},  {"gold", rgba(240, 200, 70)},    {"garnet", rgba(170, 40, 60)},
        {"obsidian", rgba(40, 28, 60)}, {"ash", rgba(90, 84, 84)},       {"brimstone", rgba(200, 170, 40)},
        {"bone", rgba(230, 224, 200)},  {"hell", rgba(120, 40, 36)},     {"lava", rgba(255, 120, 30)},
        {"water", rgba(60, 110, 220)},  {"coral", rgba(240, 110, 140)},  {"deepstone", rgba(70, 70, 82)},
    };
    for (const Known& k : kKnown)
        if (name.find(k.key) != std::string_view::npos)
            return k.color;
    const u64 h = mix64(static_cast<u64>(block) * 0x9E37ull);
    return rgba(96 + static_cast<u32>(h & 127u), 96 + static_cast<u32>((h >> 8) & 127u), 96 + static_cast<u32>((h >> 16) & 127u));
}

void EntityView::addItem(const creatures::SmoothedEntity& s) {
    // Dropped items: a small block that spins and bobs, coloured like the block
    // the item places (non-block items are a neutral parcel, see blockColor).
    const net::EntityState& e = s.state;
    const f32 t = m_time + static_cast<f32>(e.id % 61) * 0.5f;
    const quat spin = glm::angleAxis(t * 1.8f, vec3(0.0f, 1.0f, 0.0f));
    creatures::PosedBox b;
    b.rotation = vec4(spin.x, spin.y, spin.z, spin.w);
    b.halfExtents = vec3(0.125f);
    b.center = e.position + vec3(0.0f, 0.2f + 0.06f * std::sin(t * 2.5f), 0.0f);
    world::BlockId block = world::kInvalidBlock;
    if (m_content && m_content->items.valid(e.item))
        block = m_content->items.info(e.item).block;
    b.color = m_registry ? blockColor(*m_registry, block) : creatures::rgba(214, 196, 160);
    m_posed.push_back(b);
}

void EntityView::addArrow(const creatures::SmoothedEntity& s) {
    // An arrow: shaft, iron head and fletching, pointing along its flight
    // (yaw/pitch); box space -Z is forward.
    using creatures::rgba;
    const net::EntityState& e = s.state;
    const quat q = glm::angleAxis(e.yaw, vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(e.pitch, vec3(1.0f, 0.0f, 0.0f));
    const vec4 rot(q.x, q.y, q.z, q.w);
    const auto part = [&](vec3 centre, vec3 half, u32 color) {
        creatures::PosedBox b;
        b.rotation = rot;
        b.center = e.position + q * centre;
        b.halfExtents = half;
        b.color = color;
        m_posed.push_back(b);
    };
    part(vec3(0.0f, 0.0f, 0.05f), vec3(0.018f, 0.018f, 0.33f), rgba(170, 128, 80));  // shaft
    part(vec3(0.0f, 0.0f, -0.32f), vec3(0.035f, 0.035f, 0.05f), rgba(120, 124, 132)); // head
    part(vec3(0.0f, 0.0f, 0.33f), vec3(0.06f, 0.008f, 0.07f), rgba(236, 232, 222));   // fletching
    part(vec3(0.0f, 0.0f, 0.33f), vec3(0.008f, 0.06f, 0.07f), rgba(200, 60, 56));
}

bool EntityView::isFireball(u16 item) const {
    return m_content && m_content->items.valid(item) && m_content->items.info(item).name == "fireball";
}

void EntityView::addFireball(const creatures::SmoothedEntity& s) {
    // A burning ball: a white-hot core in two tumbling shells of flame, with a
    // short trail behind it. Emissive, so it reads in the dark of hell.
    using creatures::rgba;
    const net::EntityState& e = s.state;
    const f32 spin = m_time * 9.0f + static_cast<f32>(e.id % 13);
    const auto part = [&](vec3 centre, f32 half, f32 angle, u32 color) {
        const quat q = glm::angleAxis(angle, glm::normalize(vec3(0.4f, 1.0f, 0.2f)));
        creatures::PosedBox b;
        b.rotation = vec4(q.x, q.y, q.z, q.w);
        b.center = centre;
        b.halfExtents = vec3(half);
        b.color = color;
        b.emissive = 1.0f;
        m_posed.push_back(b);
    };
    part(e.position, 0.16f, spin, rgba(255, 246, 196));
    part(e.position, 0.24f, -spin * 0.7f, rgba(255, 168, 48));
    part(e.position, 0.3f, spin * 0.4f + 0.8f, rgba(214, 68, 12));
    const f32 speed = glm::length(e.velocity);
    if (speed > 0.1f) {
        const vec3 back = -e.velocity / speed;
        part(e.position + back * 0.45f, 0.17f, spin * 1.3f, rgba(240, 120, 30));
        part(e.position + back * 0.8f, 0.1f, -spin, rgba(190, 60, 20));
    }
}

// An experience orb: a small glowing green-gold gem that bobs and spins,
// bigger for more points (`count`).
void EntityView::addXpOrb(const creatures::SmoothedEntity& s) {
    using creatures::rgba;
    const net::EntityState& e = s.state;
    const f32 t = m_time + static_cast<f32>(e.id % 61) * 0.41f;
    const f32 size = std::min(0.06f + 0.012f * std::log2(1.0f + static_cast<f32>(e.count)), 0.14f);
    const quat q = glm::angleAxis(t * 2.2f, vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(0.6f, vec3(1.0f, 0.0f, 1.0f) * 0.7071f);
    const vec3 centre = e.position + vec3(0.0f, 0.18f + 0.05f * std::sin(t * 3.0f), 0.0f);
    const f32 pulse = 0.5f + 0.5f * std::sin(t * 5.0f);
    creatures::PosedBox b;
    b.rotation = vec4(q.x, q.y, q.z, q.w);
    b.center = centre;
    b.halfExtents = vec3(size);
    b.color = pulse > 0.5f ? rgba(178, 240, 70) : rgba(226, 236, 90);
    b.emissive = 1.0f;
    m_posed.push_back(b);
    b.halfExtents = vec3(size * 0.45f);
    b.color = rgba(250, 255, 200);
    m_posed.push_back(b);
}

void EntityView::push(const net::ServerUpdate& u) { m_interp.push(u.tick, u.entities, u.despawned); }

std::span<const render::EntityBox> EntityView::build(f32 dt, f32 tickRateHz, std::span<const net::PlayerId> localPlayers,
                                                     std::span<const vec3> cameras, f32 maxDistance) {
    DC_PROFILE_ZONE();
    m_time = std::fmod(m_time + std::max(dt, 0.0f), 3600.0f);
    m_interp.update(dt, tickRateHz, m_smoothed);
    m_posed.clear();
    m_players.clear();
    m_items.clear();
    m_models.clear();
    const creatures::Catalog& catalog = creatures::defaultCatalog();
    const f32 max2 = maxDistance * maxDistance;
    for (const creatures::SmoothedEntity& s : m_smoothed) {
        const net::EntityState& e = s.state;
        if (e.kind == net::EntityKind::Player && e.mode == static_cast<u8>(world::GameMode::Spectator))
            continue; // spectators are unseen (their own camera still works)
        if (e.kind == net::EntityKind::Player) {
            const bool local = std::find(localPlayers.begin(), localPlayers.end(), e.owner) != localPlayers.end();
            m_players.push_back({e.owner, e.position, e.velocity, e.yaw, s.walkPhase, s.hurt, local, e.item, e.anim, e.armor,
                                  e.shield, e.blocking, e.effects});
            if (local || !m_playerBoxes)
                continue;
        }
        bool visible = cameras.empty();
        for (const vec3& c : cameras) {
            const vec3 d = e.position - c;
            visible |= glm::dot(d, d) < max2;
        }
        if (!visible)
            continue;
        if (e.kind == net::EntityKind::Projectile) {
            if (isFireball(e.item))
                addFireball(s);
            else
                addArrow(s);
            continue;
        }
        if (e.kind == net::EntityKind::XpOrb) {
            addXpOrb(s);
            continue;
        }
        if (e.kind == net::EntityKind::Item) {
            m_items.push_back(e);
            if (m_itemBoxes)
                addItem(s);
            continue;
        }
        creatures::PoseInput pose;
        pose.position = e.position;
        pose.yaw = e.yaw;
        pose.pitch = e.pitch;
        pose.variant = e.variant;
        pose.time = m_time + static_cast<f32>(e.id % 97) * 0.37f; // desynchronise idle loops
        pose.walkPhase = s.walkPhase;
        pose.hurt = s.hurt;
        if (e.kind == net::EntityKind::Player) {
            const f32 speed = glm::length(vec2(e.velocity.x, e.velocity.z));
            pose.anim = speed > 5.0f ? creatures::Anim::Run : speed > 0.3f ? creatures::Anim::Walk : creatures::Anim::Idle;
            creatures::poseModel(creatures::playerModel(), pose, m_posed);
            continue;
        }
        if (e.archetype == creatures::kNoArchetype || e.archetype >= catalog.size())
            continue;
        pose.anim = static_cast<creatures::Anim>(std::min<u8>(e.anim, static_cast<u8>(creatures::Anim::Count) - 1));
        if (m_figures) {
            if (const FigureModels::Entry* fig = m_figures->find(e.archetype, e.variant)) {
                FigurePose fp;
                fp.feet = e.position;
                fp.yaw = e.yaw;
                fp.speed = glm::length(vec2(e.velocity.x, e.velocity.z));
                fp.walkPhase = s.walkPhase;
                fp.hurt = s.hurt;
                fp.time = pose.time;
                fp.anim = pose.anim;
                fp.recolor = figureRecolor(*fig->spec, e.id);
                m_models.push_back(poseFigure(fig->model, *fig->spec, fp, fig->height));
                continue;
            }
        }
        pose.growth = static_cast<f32>(e.growth) / 255.0f;
        pose.sheared = (e.creatureFlags & net::kCreatureSheared) != 0;
        const usize first = m_posed.size();
        creatures::poseModel(catalog.get(e.archetype).model, pose, m_posed);
        if ((e.creatureFlags & net::kCreatureInLove) != 0 && m_posed.size() > first) {
            // A small bobbing heart above an animal that is ready to breed.
            f32 top = e.position.y;
            for (usize i = first; i < m_posed.size(); ++i)
                top = std::max(top, m_posed[i].center.y + m_posed[i].halfExtents.y);
            const f32 bob = 0.08f * std::sin(pose.time * 3.0f);
            creatures::PosedBox heart;
            heart.center = vec3(e.position.x, top + 0.35f + bob, e.position.z);
            heart.halfExtents = vec3(0.09f);
            heart.color = 0xFF5A4AE8u; // ABGR: warm pink-red
            heart.emissive = 0.6f;
            m_posed.push_back(heart);
        }
    }
    m_boxes.resize(m_posed.size());
    for (usize i = 0; i < m_posed.size(); ++i) {
        const creatures::PosedBox& p = m_posed[i];
        m_boxes[i] = {p.rotation, p.center, p.color, p.halfExtents, p.emissive};
    }
    return m_boxes;
}

} // namespace dc::client
