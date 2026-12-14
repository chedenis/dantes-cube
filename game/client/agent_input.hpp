#pragma once
// Drives a local player of the real game with the agent (game/agent): the
// agent's absolute look becomes mouse-style look deltas, its moves and clicks
// become the same InputSnapshot a keyboard and mouse produce. Commands come
// from a script file and/or standard input (one per line, see agent.hpp);
// events and a state line every second go to a JSON-lines log.
//
//   dantes_cube --agent script.txt --agent-log run.jsonl
//   dantes_cube --agent - --agent-log -        (commands on stdin, log on stdout)

#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>

#include "agent.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/view.hpp"
#include "dc/sim/sim.hpp"

namespace dc::game {

// HUD text for one view: position, facing and surroundings from the server's
// copy of the player when it is in-process (sim and player set), else from
// the camera alone. agent: add its status line.
std::string hudFor(const render::View& view, const sim::Sim* sim, const sim::PlayerInfo* player,
                   const world::BlockRegistry& registry, const agent::Agent* agent, bool detailed);

class AgentInput {
public:
    // script: a file of commands, "-" for stdin, or empty for none.
    // log: a file to write JSON lines to, "-" for stdout, or empty for none.
    AgentInput(const world::BlockRegistry& registry, const std::string& script, const std::string& log);
    ~AgentInput();

    // Input for this frame. sim and player: the in-process server and the
    // player the agent drives (null before the player joins: no input).
    platform::InputSnapshot input(const sim::Sim* sim, const sim::PlayerInfo* player, f32 dt);

    const agent::Agent& agent() const { return m_agent; }
    // The yaw/pitch the camera has now (the sum of every look delta sent).
    f32 yaw() const { return m_yaw; }
    f32 pitch() const { return m_pitch; }

private:
    struct StdinQueue;
    agent::Agent m_agent;
    std::shared_ptr<StdinQueue> m_stdin;
    std::ofstream m_logFile;
    std::ostream* m_log = nullptr;
    f32 m_yaw = 0.0f, m_pitch = 0.0f;
    f64 m_sinceState = 0.0;
};

} // namespace dc::game
