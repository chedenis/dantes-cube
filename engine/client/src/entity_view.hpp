#pragma once
// Turns replicated entities into boxes for the renderer: interpolates server
// states, picks each entity's box model (creature archetype or the player
// model), poses it and culls by distance. Local players are not drawn (the
// camera is inside them).

#include <array>
#include <span>
#include <vector>

#include "dc/creatures/interpolation.hpp"
#include "dc/creatures/model.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/render/entity.hpp"
#include "dc/render/model.hpp"
#include "dc/world/block.hpp"

namespace dc::client {

class FigureModels;

// A replicated player seen this frame (local ones included), for avatars.
struct PlayerSighting {
    net::PlayerId owner = net::kInvalidPlayer;
    vec3 position{0.0f}; // feet, interpolated
    vec3 velocity{0.0f};
    f32 yaw = 0.0f;
    f32 walkPhase = 0.0f;
    f32 hurt = 0.0f;
    bool local = false;
    u16 item = 0;  // held item (items::ItemId), 0 = empty hand
    u8 anim = 0;   // swing counter and bow bit (net::EntityState::anim)
    std::array<u16, 4> armor{}; // worn armour items, head first (net::EntityState::armor)
    u16 shield = 0;             // offhand shield item (net::EntityState::shield), 0 = none
    bool blocking = false;      // shield raised
    u32 effects = 0;            // status effect bits (net::EntityState::effects)
};

class EntityView {
public:
    explicit EntityView(const world::BlockRegistry* registry = nullptr, const items::Content* content = nullptr)
        : m_registry(registry), m_content(content) {}

    void push(const net::ServerUpdate& update);
    // cameras: local camera positions (for distance culling).
    // Returns the boxes for this frame (valid until the next call).
    std::span<const render::EntityBox> build(f32 dt, f32 tickRateHz, std::span<const net::PlayerId> localPlayers,
                                             std::span<const vec3> cameras, f32 maxDistance);

    // Players seen by the last build() (local ones included, never culled).
    // With player boxes off, build() leaves players out of the boxes so the
    // client can draw them as avatar models instead.
    std::span<const PlayerSighting> players() const { return m_players; }
    void setPlayerBoxes(bool enabled) { m_playerBoxes = enabled; }

    // Dropped items seen by the last build() (smoothed, distance culled). With
    // item boxes off, build() leaves them out of the boxes so the client can
    // draw them textured (item_quads.hpp) instead.
    std::span<const net::EntityState> items() const { return m_items; }
    void setItemBoxes(bool enabled) { m_itemBoxes = enabled; }
    // Creatures that have a loaded figure model (townsfolk, chickens) are
    // drawn as model instances instead of boxes; models() holds them after
    // build(). Null: everything is boxes.
    void setFigures(const FigureModels* figures) { m_figures = figures; }
    std::span<const render::ModelInstance> models() const { return m_models; }
    // Every entity as of the last build() (interpolated, not culled): picking.
    std::span<const creatures::SmoothedEntity> smoothed() const { return m_smoothed; }

    // Representative colour of a block (dropped items, held blocks): from a
    // small table of known block names, else a stable colour from the name.
    static u32 blockColor(const world::BlockRegistry& registry, world::BlockId block);

private:
    void addItem(const creatures::SmoothedEntity& s);
    void addArrow(const creatures::SmoothedEntity& s);
    void addXpOrb(const creatures::SmoothedEntity& s);
    void addFireball(const creatures::SmoothedEntity& s); // the final boss's (dc/sim/boss.hpp)
    bool isFireball(u16 item) const;

    const world::BlockRegistry* m_registry = nullptr;
    const items::Content* m_content = nullptr; // item -> block, for dropped item colours
    creatures::EntityInterpolator m_interp;
    std::vector<creatures::SmoothedEntity> m_smoothed;
    std::vector<creatures::PosedBox> m_posed;
    std::vector<render::EntityBox> m_boxes;
    std::vector<PlayerSighting> m_players;
    std::vector<net::EntityState> m_items;
    std::vector<render::ModelInstance> m_models;
    const FigureModels* m_figures = nullptr;
    bool m_playerBoxes = true;
    bool m_itemBoxes = true;
    f32 m_time = 0.0f;
};

} // namespace dc::client
