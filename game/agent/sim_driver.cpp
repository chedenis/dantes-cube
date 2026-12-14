#include "sim_driver.hpp"

#include <cmath>

#include "dc/world/fluid.hpp"
#include "dc/world/raycast.hpp"

namespace dc::agent {

Observation observe(const sim::Sim& sim, const sim::PlayerInfo& p, f32 yaw) {
    Observation o;
    o.feet = p.move.position;
    o.velocity = p.move.velocity;
    o.yaw = yaw;
    o.pitch = p.pitch;
    o.onGround = p.move.onGround;
    o.crouching = p.move.crouching;
    const world::World& w = sim.world();
    o.immersion = world::playerImmersion(p.move, [&w](ivec3 v) { return world::fluidAt(w, v); });
    o.health = p.health;
    o.maxHealth = p.maxHealth;
    o.breath = p.breath;
    o.deaths = p.deaths;
    o.timeOfDay = sim.dayLengthTicks() > 0 ? sim.timeOfDay() : -1.0f;
    o.day = sim.dayNumber();
    return o;
}

SimDriver::SimDriver(sim::Sim& sim, net::PlayerId player, Agent& agent, world::BlockId placeBlock)
    : m_sim(sim), m_player(player), m_agent(agent), m_placeBlock(placeBlock) {}

const sim::PlayerInfo* SimDriver::player() const { return m_sim.player(m_player); }

Observation SimDriver::observation() const {
    const sim::PlayerInfo* p = player();
    return p ? observe(m_sim, *p, m_yaw) : Observation{};
}

net::PlayerCommand SimDriver::step() {
    net::PlayerCommand c;
    c.player = m_player;
    c.sequence = ++m_sequence;
    const sim::PlayerInfo* p = player();
    if (!p)
        return c;
    const Observation obs = observe(m_sim, *p, m_yaw);
    const Action a = m_agent.step(m_sim.world(), obs, m_sim.tickSeconds());
    m_yaw = a.yaw;
    c.move.move = a.move;
    c.move.yaw = a.yaw;
    c.move.pitch = a.pitch;
    c.pitch = a.pitch;
    c.move.jump = a.jump;
    c.move.crouch = a.crouch;
    c.move.sprint = a.sprint;
    c.attack = a.breakBlock; // the server times hold-to-break from it
    if (a.breakBlock || a.placeBlock) {
        // What the crosshair hits, exactly as the client computes it.
        const world::PlayerShape shape;
        const f32 eyeH = p->move.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
        const f32 cp = std::cos(a.pitch);
        const world::Ray ray{p->move.position + vec3(0.0f, eyeH, 0.0f),
                             {-std::sin(a.yaw) * cp, std::sin(a.pitch), -std::cos(a.yaw) * cp}};
        if (const auto hit = m_sim.world().raycast(ray, 6.0f)) {
            c.edit.kind = a.breakBlock ? net::EditKind::Break : net::EditKind::Place;
            c.edit.target = hit->block;
            c.edit.normal = hit->normal;
            c.edit.block = a.placeBlock ? m_placeBlock : world::kAir;
        }
    }
    return c;
}

bool SimDriver::runUntilIdle(f32 maxSeconds) {
    const u32 ticks = static_cast<u32>(maxSeconds / m_sim.tickSeconds());
    for (u32 i = 0; i < ticks; ++i) {
        const net::PlayerCommand c = step();
        m_sim.tick({&c, 1});
        if (m_agent.idle())
            return true;
    }
    return m_agent.idle();
}

} // namespace dc::agent
