#include "agent_input.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>
#include <sstream>
#include <thread>

#include "dc/core/log.hpp"
#include "report.hpp"
#include "sim_driver.hpp"

namespace dc::game {

// Lines typed on stdin, read by a detached thread (std::getline blocks, so
// the thread simply ends with the process).
struct AgentInput::StdinQueue {
    std::mutex mutex;
    std::deque<std::string> lines;
};

std::string hudFor(const render::View& v, const sim::Sim* sim, const sim::PlayerInfo* player,
                   const world::BlockRegistry& registry, const agent::Agent* agent, bool detailed) {
    // The camera looks along -Z of its view matrix (third person too).
    const vec3 fwd = -vec3(v.viewMatrix[0][2], v.viewMatrix[1][2], v.viewMatrix[2][2]);
    agent::Observation obs;
    const bool local = sim && player;
    if (local)
        obs = agent::observe(*sim, *player, 0.0f);
    else
        obs.feet = v.position - vec3(0.0f, 1.62f, 0.0f);
    obs.yaw = agent::yawToward(fwd.x, fwd.z);
    obs.pitch = std::asin(std::clamp(fwd.y, -1.0f, 1.0f));
    obs.timeOfDay = v.timeOfDay;
    obs.day = local ? sim->dayNumber() : 0;
    agent::HudOptions ho;
    ho.detailed = detailed;
    return agent::hudText(obs, local ? &sim->world() : nullptr, registry, agent, ho);
}

AgentInput::AgentInput(const world::BlockRegistry& registry, const std::string& script, const std::string& log)
    : m_agent(registry) {
    if (script == "-") {
        m_stdin = std::make_shared<StdinQueue>();
        std::thread([q = m_stdin] {
            std::string line;
            while (std::getline(std::cin, line)) {
                std::scoped_lock lock(q->mutex);
                q->lines.push_back(line);
            }
        }).detach();
    } else if (!script.empty()) {
        std::ifstream f(script);
        if (!f)
            DC_LOG_ERROR("agent: cannot read script '{}'", script);
        std::stringstream ss;
        ss << f.rdbuf();
        m_agent.enqueueScript(ss.str());
    }
    if (log == "-")
        m_log = &std::cout;
    else if (!log.empty()) {
        m_logFile.open(log);
        if (m_logFile)
            m_log = &m_logFile;
        else
            DC_LOG_ERROR("agent: cannot write log '{}'", log);
    }
}

AgentInput::~AgentInput() = default;

platform::InputSnapshot AgentInput::input(const sim::Sim* sim, const sim::PlayerInfo* player, f32 dt) {
    using platform::Action;
    platform::InputSnapshot s;
    s.connected = true;
    s.device = platform::DeviceKind::KeyboardMouse;
    if (m_stdin) {
        std::deque<std::string> lines;
        {
            std::scoped_lock lock(m_stdin->mutex);
            lines.swap(m_stdin->lines);
        }
        for (const std::string& l : lines)
            m_agent.enqueueScript(l);
    }
    if (!sim || !player)
        return s;
    const agent::Observation obs = agent::observe(*sim, *player, m_yaw);
    const agent::Action a = m_agent.step(sim->world(), obs, dt);

    // Absolute look -> deltas; the camera adds them, wraps yaw and clamps pitch the same way.
    constexpr f32 kPi = std::numbers::pi_v<f32>;
    f32 dYaw = std::fmod(a.yaw - m_yaw + kPi, 2.0f * kPi);
    if (dYaw < 0.0f)
        dYaw += 2.0f * kPi;
    dYaw -= kPi;
    const f32 dPitch = a.pitch - m_pitch;
    m_yaw += dYaw;
    if (m_yaw >= kPi || m_yaw < -kPi)
        m_yaw -= 2.0f * kPi * std::floor((m_yaw + kPi) / (2.0f * kPi));
    m_pitch = std::clamp(m_pitch + dPitch, -1.5620696f, 1.5620696f); // the camera's 89.5 degrees
    s.look = {dYaw, dPitch};
    s.move = a.move;
    auto hold = [&](Action act) { s.down.set(static_cast<usize>(act)); };
    auto tap = [&](Action act) {
        s.down.set(static_cast<usize>(act));
        s.pressed.set(static_cast<usize>(act));
    };
    if (a.jump)
        hold(Action::Jump);
    if (a.crouch)
        hold(Action::Crouch);
    if (a.sprint)
        hold(Action::Sprint);
    if (a.breakBlock)
        tap(Action::Break);
    if (a.placeBlock)
        tap(Action::Place);

    if (m_log) {
        for (const agent::AgentEvent& e : m_agent.takeEvents())
            *m_log << agent::eventJson(e) << '\n';
        m_sinceState += dt;
        if (m_sinceState >= 1.0) {
            m_sinceState = 0.0;
            *m_log << agent::stateJson(obs, sim->world(), sim->world().registry(), &m_agent, m_agent.time(),
                                       sim->currentTick())
                   << '\n';
        }
        m_log->flush();
    } else {
        m_agent.takeEvents();
    }
    return s;
}

} // namespace dc::game
