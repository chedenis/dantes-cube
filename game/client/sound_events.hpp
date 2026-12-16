#pragma once
// Turns the client's SoundEvents into named sound requests for the audio
// engine (dc/audio/sfx.hpp), and the UI's cues into "ui.*" sounds.
//
//   * BlockMaterials: which material a block sounds like, read from
//     assets/sounds/materials.cfg ("material = pattern ...", '*' globs on the
//     block's family name, first matching line wins). Water and lava blocks
//     are "water" / "lava" before the table is consulted.
//   * soundName(): the dotted sound name for an event ("step.grass",
//     "creature.hurt.rabbit"), written into a reused buffer.
//   * toRequest(): position, volume and pitch for the event.

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/audio/sfx.hpp"
#include "dc/client/client.hpp"
#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "inventory_ui.hpp"
#include "menu_ui.hpp"

namespace dc::creatures {
class Catalog;
}

namespace dc::game {

// '*' matches any run of characters (also none); everything else literally.
bool globMatch(std::string_view pattern, std::string_view text);

class BlockMaterials {
public:
    // "material = pattern [pattern ...]" lines; '#' starts a comment. Bad lines
    // (no '=', no material or no pattern) are skipped and counted.
    static BlockMaterials parse(std::string_view text, u32* badLines = nullptr);

    // Material of a block name by the rules alone ("" if no line matches).
    std::string_view match(std::string_view blockName) const;

    // Builds the per-block table for `registry` (fluids first, then the rules
    // on the family block's name). Call once per registry.
    void resolve(const world::BlockRegistry& registry);
    // Material of a resolved block; "" if none (or the id is out of range).
    std::string_view material(world::BlockId id) const;

    usize ruleCount() const { return m_rules.size(); }

private:
    struct Rule {
        std::string material;
        std::vector<std::string> patterns;
    };
    u16 intern(std::string_view material);

    std::vector<Rule> m_rules;
    std::vector<std::string> m_materials; // distinct names; index + 1 is stored per block
    std::vector<u16> m_byBlock;           // 0 = no material
};

// Catalog names by archetype id (id 0, "no archetype", is empty).
std::vector<std::string> archetypeNames(const creatures::Catalog& catalog);

// The event's sound name, written into `buffer` (reused: no allocation once
// it has grown to the longest name). Valid until `buffer` changes.
std::string_view soundName(const client::SoundEvent& event, const BlockMaterials& materials,
                           std::span<const std::string> archetypes, std::string& buffer);

// Volume of a local player's own footsteps (others' are full).
inline constexpr f32 kLocalFootstepVolume = 0.7f;

// Whether the event is a sound of a local player's own body (hurt, eat, pick
// up, swing, ...), which that player hears in their head rather than in the world.
bool ownBodySound(const client::SoundEvent& event);

// The request for an event named `name`. Own-body sounds of a local player are
// not positional when there is exactly one local player; with split screen
// everything is positional, so each sound is placed in the world.
audio::SoundRequest toRequest(const client::SoundEvent& event, std::string_view name, u32 localPlayers);

// "ui.click", "ui.hover", ...
std::string_view uiSoundName(UiSound sound);

// InventoryAccess that forwards to another and queues the UI cue of each
// request: a craft ("ui.craft", or "ui.error" when `content` says the
// inventory lacks the inputs), a slot move ("ui.click").
class SoundingInventoryAccess final : public InventoryAccess {
public:
    SoundingInventoryAccess(InventoryAccess& inner, std::vector<UiSound>& queue,
                            const items::Content* content = nullptr)
        : m_inner(inner), m_queue(queue), m_content(content) {}
    const net::InventorySnapshot* inventory(u32 local) const override { return m_inner.inventory(local); }
    u32 selectedSlot(u32 local) const override { return m_inner.selectedSlot(local); }
    void requestCraft(u32 local, items::RecipeId recipe, u8 times) override;
    void requestMoveSlot(u32 local, u8 from, u8 to, u8 count = 0) override;
    void requestDrop(u32 local, u8 slot, u8 count) override { m_inner.requestDrop(local, slot, count); }
    const net::ContainerSnapshot* container(u32 local) const override { return m_inner.container(local); }
    void requestCloseContainer(u32 local) override { m_inner.requestCloseContainer(local); }
    // Everything else forwards as is: a method left out here silently falls
    // back to InventoryAccess's default (that is how right clicking a
    // workbench stopped opening its recipes in the game).
    void requestEnchant(u32 local, u8 offer) override { m_inner.requestEnchant(local, offer); }
    void requestTrade(u32 local, u16 offer, u8 times) override { m_inner.requestTrade(local, offer, times); }
    bool stationNear(u32 local, world::BlockId station) const override { return m_inner.stationNear(local, station); }
    std::optional<world::BlockId> takeStationUse(u32 local) override { return m_inner.takeStationUse(local); }

private:
    InventoryAccess& m_inner;
    std::vector<UiSound>& m_queue;
    const items::Content* m_content;
};

// Queues ui.open / ui.close when a screen (inventory, sign editor) of any
// local player opens or closes. `open[i]`: whether player i's screen is open now.
class ScreenSounds {
public:
    void update(std::span<const bool> open, std::vector<UiSound>& queue);

private:
    std::vector<bool> m_wasOpen;
};

} // namespace dc::game
