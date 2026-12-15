#pragma once
// Server-side animal husbandry (private to sim): what happens when a player
// uses an item on a creature, eggs that animals lay, and the save file for
// kept creatures (pets, bred and fed animals). The creature system does the
// animal side (dc/creatures/system.hpp); this is the player and item side.
//
// Using (PlayerCommand::use, the press) with a creature under the crosshair,
// within reach and not behind a block, tries in order: shears shear it, an
// empty bucket milks it, a dye colours it, food feeds it (breeding, growing,
// taming, healing), and anything else (an empty hand too) makes the user's
// own pet sit or stand. A press used on a creature is spent: it does not
// also start eating or drawing a bow until it is let go.

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "dc/creatures/system.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"

namespace dc::sim {

class Husbandry {
public:
    struct Hooks {
        std::function<void(vec3 at, vec3 velocity, items::ItemStack, f32 pickupDelaySeconds)> spawnDropped;
        std::function<void(net::PlayerId)> inventoryChanged;
        std::function<bool(ivec3)> solid; // unloaded chunks count as solid
        // Statistics for advancements: "tamed" per pet, "bred" per pair the
        // player put in love (two of one kind within kPairSeconds).
        std::function<void(net::PlayerId, std::string_view key)> stat;
    };
    static constexpr f32 kPairSeconds = 30.0f;

    Husbandry(const SimConfig& config, creatures::CreatureSystem& creatures, Hooks hooks, u64 seed);

    // One player command (after movement). Returns true while this press of
    // `use` went to a creature (the caller then ignores `use` for eating).
    bool command(PlayerInfo& p, f32 yaw, const net::PlayerCommand& c);
    // Once per tick after the creatures moved: laid eggs fall as items.
    void tick();
    void forget(net::PlayerId player);

    // A player's stable key for pet ownership (from the name).
    static u64 ownerKey(std::string_view playerName);
    // Name of the item in the player's selected slot ("" when empty or no content).
    std::string_view heldName(const PlayerInfo& p) const;

    // The kept-creatures file: one creature per line, by archetype name.
    static std::string encode(std::span<const creatures::SavedCreature> creatures);
    static std::vector<creatures::SavedCreature> decode(std::string_view text, std::vector<std::string>* warnings = nullptr);

private:
    struct PerPlayer {
        net::PlayerId id = net::kInvalidPlayer;
        bool usePrev = false;
        bool spent = false; // this press went to a creature
        // The last animal this player put in love, to credit a bred pair.
        net::EntityId lover = net::kInvalidEntity;
        creatures::ArchetypeId loverKind = creatures::kNoArchetype;
        u64 loverTick = 0;
    };
    PerPlayer& per(net::PlayerId id);
    net::EntityId aimed(const PlayerInfo& p, f32 yaw);
    bool interact(PlayerInfo& p, net::EntityId target);
    void noteFed(const PlayerInfo& p, net::EntityId target, creatures::FeedResult r);
    void consumeOne(PlayerInfo& p);
    void giveOrDrop(PlayerInfo& p, items::ItemStack stack);
    u16 roll(u16 lo, u16 hi);

    const SimConfig& m_config;
    creatures::CreatureSystem& m_creatures;
    Hooks m_hooks;
    u64 m_rng;
    u64 m_tick = 0;
    std::vector<PerPlayer> m_players;
    std::vector<creatures::Target> m_targets; // scratch
    std::vector<creatures::Laid> m_laid;      // scratch
};

} // namespace dc::sim
