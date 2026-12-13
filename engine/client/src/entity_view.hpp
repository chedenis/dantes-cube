#pragma once
// Turns replicated entities into boxes for the renderer: interpolates server
// states, picks each entity's box model (creature archetype or the player
// model), poses it and culls by distance. Local players are not drawn (the
// camera is inside them).

#include <span>
#include <vector>

#include "dc/creatures/interpolation.hpp"
#include "dc/creatures/model.hpp"
#include "dc/net/protocol.hpp"
#include "dc/render/entity.hpp"
#include "dc/world/block.hpp"

namespace dc::client {

class EntityView {
public:
    explicit EntityView(const world::BlockRegistry* registry = nullptr) : m_registry(registry) {}

    void push(const net::ServerUpdate& update);
    // cameras: local camera positions (for distance culling).
    // Returns the boxes for this frame (valid until the next call).
    std::span<const render::EntityBox> build(f32 dt, f32 tickRateHz, std::span<const net::PlayerId> localPlayers,
                                             std::span<const vec3> cameras, f32 maxDistance);

    // Representative colour of a block (dropped items, held blocks): from a
    // small table of known block names, else a stable colour from the name.
    static u32 blockColor(const world::BlockRegistry& registry, world::BlockId block);

private:
    void addItem(const creatures::SmoothedEntity& s);

    const world::BlockRegistry* m_registry = nullptr;
    creatures::EntityInterpolator m_interp;
    std::vector<creatures::SmoothedEntity> m_smoothed;
    std::vector<creatures::PosedBox> m_posed;
    std::vector<render::EntityBox> m_boxes;
    f32 m_time = 0.0f;
};

} // namespace dc::client
