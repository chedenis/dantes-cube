#pragma once
// Runs an Agent against an in-process sim::Sim with no window or renderer:
// each tick it observes the player the server simulates, steps the agent and
// sends the result as that player's PlayerCommand, the same message the
// game client sends. Break and place go through the server's own rules
// (reach, what the crosshair ray hits), so a headless run digs and builds
// exactly as the agent would in the game window.

#include <string>
#include <vector>

#include "agent.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"

namespace dc::agent {

// Observation of a player from the server's state.
Observation observe(const sim::Sim& sim, const sim::PlayerInfo& player, f32 yaw);

class SimDriver {
public:
    // placeBlock: what Place puts down without item content (free placement);
    // with content the server uses the selected hotbar slot instead.
    SimDriver(sim::Sim& sim, net::PlayerId player, Agent& agent, world::BlockId placeBlock);

    // Steps the agent once and returns the command to pass to Sim::tick.
    net::PlayerCommand step();

    // Ticks the sim (with this player's command only) until the agent is idle
    // or maxSeconds of game time pass. Returns true if the agent went idle.
    bool runUntilIdle(f32 maxSeconds);

    const sim::PlayerInfo* player() const;
    Observation observation() const;
    f32 yaw() const { return m_yaw; }

private:
    sim::Sim& m_sim;
    net::PlayerId m_player;
    Agent& m_agent;
    world::BlockId m_placeBlock;
    u32 m_sequence = 0;
    f32 m_yaw = 0.0f;
};

} // namespace dc::agent
