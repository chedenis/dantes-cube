#pragma once
// Client side of combat (private to dc::client): what the HUD and the world
// show around fights. The server decides every hit; this only predicts and
// draws.
//
//  * Watches replicated health: a drop on any creature or remote player pops a
//    floating damage number above it; a drop on a local player starts the red
//    hurt flash and heart shake (PlayerStatus::hurt).
//  * Predicts each local player's swing cooldown and bow draw from the held
//    weapon, so the HUD's cooldown arc and the bow pull feel instant.
//  * Picks the creature under the crosshair (for the name and health bar, and
//    so left click attacks it instead of mining the block behind).

#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "dc/client/client.hpp"
#include "dc/creatures/interpolation.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/render/ui.hpp"

namespace dc::client {

struct EntityPick {
    net::EntityId id = net::kInvalidEntity;
    f32 distance = 0.0f;
    net::EntityKind kind = net::EntityKind::Creature;
    u16 archetype = 0;
    u16 health = 0;
    u16 maxHealth = 0;
};

// Nearest creature (monster, animal or villager) box hit by the ray within
// maxDistance, from interpolated states. Players, items and arrows are skipped.
std::optional<EntityPick> pickEntity(std::span<const creatures::SmoothedEntity> entities, vec3 origin, vec3 dir,
                                     f32 maxDistance);

// The final boss (dc/sim/boss.hpp) if it is alive within `radius` of
// `position`: its health bar stays up all fight, not only under the crosshair.
std::optional<EntityPick> nearestBoss(std::span<const creatures::SmoothedEntity> entities, vec3 position, f32 radius);

class CombatView {
public:
    void setLocalPlayers(std::span<const net::PlayerId> ids);
    // Every server update, before it is applied (health changes need the old value).
    void observe(const net::ServerUpdate& update);

    // Once per frame per local player: the held item, whether attack/use are
    // held (and attack is not mining a block), and the crosshair target.
    void updateLocal(u32 local, const items::ItemDesc* held, bool attacking, bool drawing,
                     const std::optional<EntityPick>& target, f32 dt);
    // Once per frame per local player: whether it is eating the held food
    // (use held on food), for the progress bar. The server does the eating.
    // Returns true when a bite finishes (for the eat sound).
    bool updateEating(u32 local, const items::ItemDesc* held, bool eating, f32 dt);
    void update(f32 dt);
    // The boss nearby (nearestBoss), shown when nothing is under the crosshair.
    void setBoss(u32 local, const std::optional<EntityPick>& boss);

    // Food bar from the server (0 before the first update).
    u8 food(u32 local) const { return local < m_local.size() ? m_local[local].food : u8{0}; }

    PlayerStatus status(u32 local) const;
    // Swings predicted locally since start (held-item animation).
    u32 localSwings(u32 local) const { return local < m_local.size() ? m_local[local].swings : 0; }

    // Floating damage numbers, billboarded for each view (one camera right
    // vector per view, bit i of the view mask for view i).
    void appendQuads(std::vector<render::WorldQuad>& out, std::span<const vec3> cameraRight,
                     std::span<const vec3> cameraPos) const;

private:
    struct Local {
        net::PlayerId id = net::kInvalidPlayer;
        u16 health = 0, maxHealth = 0;
        u8 breath = 255;
        u8 food = 0;
        u16 shield = 0;        // offhand item (EntityState::shield)
        bool blocking = false;
        std::vector<net::EffectInfo> effects; // latest EffectsSnapshot
        u16 xpLevel = 0;
        u8 xpBar = 0;
        f32 eatSeconds = 0.0f;   // eating the held food (predicted)
        f32 eatFull = 1.6f;
        f32 hurt = 0.0f;
        f32 cooldown = 0.0f;     // seconds until the next swing
        f32 cooldownFull = 0.4f; // the last swing's cooldown
        bool weaponSwing = false; // the last swing was with a weapon (fists and tools show no cooldown bar)
        f32 drawSeconds = 0.0f;
        f32 drawFull = 1.0f;
        u32 swings = 0;
        std::optional<EntityPick> target;
        std::optional<EntityPick> boss;
    };
    struct Number {
        vec3 pos{0.0f};
        u16 amount = 0;
        f32 age = 0.0f;
        u32 color = 0;
    };
    std::vector<Local> m_local;
    std::unordered_map<net::EntityId, u16> m_health; // last known health per entity
    std::vector<Number> m_numbers;
    u64 m_jitter = 0x5EED;
};

} // namespace dc::client
