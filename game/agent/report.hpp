#pragma once
// Text views of a player's situation, for people and for agents:
//   hudText    the on-screen coordinate HUD (View::hudText)
//   asciiMap   a top-down map around the player, north up
//   stateJson  one JSON object per line for tools that read the game's state
// All read the world only.

#include <string>

#include "agent.hpp"
#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/world.hpp"

namespace dc::agent {

struct HudOptions {
    bool detailed = false;     // F3: add what you look at, breath, the agent's plan
    bool showAgent = true;     // add the agent's status line when an agent is given
};

// Line 1: "X 12.4  Y 64.0  Z -5.7   block 12 64 -6   chunk 0 2 -1"
// Line 2: "Facing NE 45   pitch -10"  (+ "  | in water" etc.)
// More lines when detailed. world may be null (remote server): then only
// position and facing are shown. lookingAt: the crosshair target, if any.
std::string hudText(const Observation& obs, const world::World* world, const world::BlockRegistry& registry,
                    const Agent* agent, const HudOptions& options = {});

// Top-down map of the (2r+1)^2 columns around the player, north (-Z) up,
// east (+X) right. Each character is the column's floor relative to the
// player's feet, so routes and traps read at a glance:
//   @ you      . same level   + one up (a jump)   # two or more up (wall)
//   - one down v two or three down   O deeper (hole, cliff)
//   ~ water    ^ lava         ? not loaded
// A header gives the centre cell; a legend follows.
std::string asciiMap(const world::World& world, const world::BlockRegistry& registry, vec3 feet, i32 radius);

// {"type":"state","t":12.5,"tick":375,"pos":[x,y,z],"cell":[..],"chunk":[..],
//  "yaw":..,"heading":..,"facing":"NE","pitch":..,"onGround":true,"water":"feet|waist|eyes|none",
//  "health":20,"breath":300,"under":"grass","feetBlock":"air","headBlock":"air",
//  "look":{"block":[..],"name":"stone","dist":2.1}|null,"agent":{"status":..,"idle":..}}
std::string stateJson(const Observation& obs, const world::World& world, const world::BlockRegistry& registry,
                      const Agent* agent, f64 time, u64 tick);

// {"type":"event","t":..,"kind":"stuck","pos":[..],"text":".."}
std::string eventJson(const AgentEvent& e);

// JSON string literal with escapes.
std::string jsonString(std::string_view s);

// Name of the block at v ("air" if the chunk is not loaded).
std::string blockName(const world::World& world, const world::BlockRegistry& registry, ivec3 v);

} // namespace dc::agent
