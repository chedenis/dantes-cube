#include "report.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "dc/world/coords.hpp"
#include "dc/world/day_cycle.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/raycast.hpp"

namespace dc::agent {
namespace {

vec3 lookDir(f32 yaw, f32 pitch) {
    const f32 cp = std::cos(pitch);
    return {-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp};
}

vec3 eyeOf(const Observation& obs) {
    const world::PlayerShape shape;
    return obs.feet + vec3(0.0f, obs.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight,
                           0.0f);
}

std::string_view waterText(const Observation& obs) {
    if (obs.immersion.eyes)
        return "eyes";
    if (obs.immersion.waist)
        return "waist";
    if (obs.immersion.feet)
        return "feet";
    return "none";
}

std::string_view fluidName(world::Fluid f) { return f == world::Fluid::Lava ? "lava" : "water"; }

f32 degrees(f32 radians) { return radians * 57.2957795f; }

} // namespace

std::string blockName(const world::World& world, const world::BlockRegistry& registry, ivec3 v) {
    if (!world.hasChunk(world::chunkOf(v)))
        return "unloaded";
    return registry.info(world.getBlock(v)).name;
}

// The block a player stands on: the one under their feet, or, at a block's
// edge where the feet hang over air, the solid block under the part of their
// box that still rests on something (the most of it first).
std::string standingOnName(const world::World& world, const world::BlockRegistry& registry, vec3 feet) {
    const ivec3 under = feetCell(feet) - ivec3(0, 1, 0);
    if (!world.hasChunk(world::chunkOf(under)))
        return "unloaded";
    if (registry.isSolid(world.getBlock(under)))
        return registry.info(world.getBlock(under)).name;
    const f32 hw = world::PlayerShape{}.halfWidth;
    f32 best = 0.0f;
    ivec3 bestCell = under;
    for (const f32 dz : {-hw, hw})
        for (const f32 dx : {-hw, hw}) {
            const ivec3 c(static_cast<i32>(std::floor(feet.x + dx)), under.y, static_cast<i32>(std::floor(feet.z + dz)));
            if (c == under || !world.hasChunk(world::chunkOf(c)) || !registry.isSolid(world.getBlock(c)))
                continue;
            // How much of the footprint lies over this cell.
            const f32 ox = std::min(feet.x + hw, static_cast<f32>(c.x + 1)) - std::max(feet.x - hw, static_cast<f32>(c.x));
            const f32 oz = std::min(feet.z + hw, static_cast<f32>(c.z + 1)) - std::max(feet.z - hw, static_cast<f32>(c.z));
            if (ox > 0.0f && oz > 0.0f && ox * oz > best) {
                best = ox * oz;
                bestCell = c;
            }
        }
    return registry.info(world.getBlock(bestCell)).name;
}

std::string jsonString(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<u8>(c) < 0x20)
                out += std::format("\\u{:04x}", static_cast<u32>(static_cast<u8>(c)));
            else
                out += c;
        }
    }
    return out + "\"";
}

std::string hudText(const Observation& obs, const world::World* world, const world::BlockRegistry& registry,
                    const Agent* agent, const HudOptions& options) {
    const ivec3 cell = feetCell(obs.feet);
    const world::ChunkCoord chunk = world::chunkOf(cell);
    std::string s = std::format("X {:.1f}  Y {:.1f}  Z {:.1f}   block {} {} {}   chunk {} {} {}", obs.feet.x, obs.feet.y,
                                obs.feet.z, cell.x, cell.y, cell.z, chunk.v.x, chunk.v.y, chunk.v.z);
    s += std::format("\nFacing {} {:.0f}   pitch {:.0f}", compass(obs.yaw), headingDegrees(obs.yaw), degrees(obs.pitch));
    if (obs.timeOfDay >= 0.0f) {
        const f32 h = world::clockHours(obs.timeOfDay);
        const auto hh = static_cast<i32>(h);
        const auto mm = static_cast<i32>((h - static_cast<f32>(hh)) * 60.0f);
        const f32 light = world::daylightAt(obs.timeOfDay);
        s += std::format("   day {} {:02}:{:02} {}", obs.day + 1, hh, mm,
                         light >= 0.75f ? "" : light <= 0.25f ? "(night)" : obs.timeOfDay > world::kNoon && obs.timeOfDay < world::kMidnight ? "(dusk)" : "(dawn)");
    }
    if (obs.immersion.fluid != world::Fluid::None) {
        if (obs.immersion.eyes)
            s += std::format("   under {} (air {:.0f} s)", fluidName(obs.immersion.fluid), static_cast<f32>(obs.breath) / 30.0f);
        else if (obs.immersion.waist)
            s += std::format("   swimming in {}", fluidName(obs.immersion.fluid));
        else
            s += std::format("   wading in {}", fluidName(obs.immersion.fluid));
    }
    if (world) {
        if (!obs.immersion.waist && !obs.immersion.eyes)
            s += std::format("\nStanding on {}", standingOnName(*world, registry, obs.feet));
        else
            s += "\n";
        if (obs.health < obs.maxHealth)
            s += std::format("   health {}/{}", obs.health, obs.maxHealth);
    }
    if (options.detailed && world) {
        const auto hit = world->raycast({eyeOf(obs), lookDir(obs.yaw, obs.pitch)}, 8.0f);
        if (hit)
            s += std::format("\nLooking at {} {} {} {} ({:.1f} m)", registry.info(hit->id).name, hit->block.x, hit->block.y,
                             hit->block.z, hit->distance);
        else
            s += "\nLooking at nothing within 8 m";
        s += std::format("\nHealth {}/{}   air {:.0f} s   deaths {}   speed {:.1f} m/s", obs.health, obs.maxHealth,
                         static_cast<f32>(obs.breath) / 30.0f, obs.deaths,
                         glm::length(vec2(obs.velocity.x, obs.velocity.z)));
    }
    if (agent && options.showAgent)
        s += "\nAgent: " + agent->status();
    return s;
}

std::string asciiMap(const world::World& world, const world::BlockRegistry& registry, vec3 feet, i32 radius) {
    const TerrainView t(world, registry);
    const ivec3 c = feetCell(feet);
    std::string s = std::format("map around {} {} {} (north up, east right, 1 char = 1 block)\n", c.x, c.y, c.z);
    for (i32 dz = -radius; dz <= radius; ++dz) {
        for (i32 dx = -radius; dx <= radius; ++dx) {
            if (dx == 0 && dz == 0) {
                s += '@';
                continue;
            }
            const ivec3 col = c + ivec3(dx, 0, dz);
            if (!world.hasChunk(world::chunkOf(col))) {
                s += '?';
                continue;
            }
            // Find the floor: from 3 above the feet level down, the first standable-on surface.
            char ch = 'O';
            for (i32 dy = 3; dy >= -4; --dy) {
                const ivec3 v = col + ivec3(0, dy, 0);
                const Terrain here = t.at(v);
                if (here == Terrain::Water || here == Terrain::Lava) {
                    ch = here == Terrain::Water ? '~' : '^';
                    break;
                }
                if (!t.passable(v)) {
                    // v is the floor block: its top is at dy + 1 relative to the feet.
                    const i32 rel = dy + 1;
                    ch = rel >= 2 ? '#' : rel == 1 ? '+' : rel == 0 ? '.' : rel == -1 ? '-' : rel >= -3 ? 'v' : 'O';
                    break;
                }
            }
            s += ch;
        }
        s += '\n';
    }
    s += "@ you  . level  + 1 up  # wall  - 1 down  v 2-3 down  O hole/cliff  ~ water  ^ lava  ? unloaded";
    return s;
}

std::string stateJson(const Observation& obs, const world::World& world, const world::BlockRegistry& registry,
                      const Agent* agent, f64 time, u64 tick) {
    const ivec3 cell = feetCell(obs.feet);
    const world::ChunkCoord chunk = world::chunkOf(cell);
    std::string s = std::format(
        "{{\"type\":\"state\",\"t\":{:.2f},\"tick\":{},\"pos\":[{:.2f},{:.2f},{:.2f}],\"cell\":[{},{},{}],"
        "\"chunk\":[{},{},{}],\"yaw\":{:.3f},\"heading\":{:.1f},\"facing\":\"{}\",\"pitch\":{:.1f},"
        "\"vel\":[{:.2f},{:.2f},{:.2f}],\"onGround\":{},\"water\":\"{}\",\"health\":{},\"breath\":{},\"deaths\":{},",
        time, tick, obs.feet.x, obs.feet.y, obs.feet.z, cell.x, cell.y, cell.z, chunk.v.x, chunk.v.y, chunk.v.z, obs.yaw,
        headingDegrees(obs.yaw), compass(obs.yaw), degrees(obs.pitch), obs.velocity.x, obs.velocity.y, obs.velocity.z,
        obs.onGround ? "true" : "false", waterText(obs), obs.health, obs.breath, obs.deaths);
    s += std::format("\"under\":{},\"feetBlock\":{},\"headBlock\":{},",
                     jsonString(blockName(world, registry, cell - ivec3(0, 1, 0))),
                     jsonString(blockName(world, registry, cell)),
                     jsonString(blockName(world, registry, cell + ivec3(0, 1, 0))));
    const auto hit = world.raycast({eyeOf(obs), lookDir(obs.yaw, obs.pitch)}, 8.0f);
    if (hit)
        s += std::format("\"look\":{{\"block\":[{},{},{}],\"name\":{},\"dist\":{:.2f}}}", hit->block.x, hit->block.y,
                         hit->block.z, jsonString(registry.info(hit->id).name), hit->distance);
    else
        s += "\"look\":null";
    if (agent)
        s += std::format(",\"agent\":{{\"status\":{},\"idle\":{},\"stuck\":{}}}", jsonString(agent->status()),
                         agent->idle() ? "true" : "false", agent->stats().stuck);
    return s + "}";
}

std::string eventJson(const AgentEvent& e) {
    return std::format("{{\"type\":\"event\",\"t\":{:.2f},\"kind\":{},\"pos\":[{:.2f},{:.2f},{:.2f}],\"text\":{}}}",
                       e.time, jsonString(e.kind), e.feet.x, e.feet.y, e.feet.z, jsonString(e.text));
}

} // namespace dc::agent
