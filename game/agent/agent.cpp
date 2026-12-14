#include "agent.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <numbers>

#include "dc/world/coords.hpp"
#include "dc/world/raycast.hpp"
#include "report.hpp"

namespace dc::agent {
namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr f32 kMaxPitch = 1.55f; // just under the camera's 89.5 degree clamp
const ivec3 kUpCell(0, 1, 0);

f32 wrapAngle(f32 a) {
    a = std::fmod(a + kPi, 2.0f * kPi);
    if (a < 0.0f)
        a += 2.0f * kPi;
    return a - kPi;
}

f32 approach(f32 from, f32 to, f32 maxStep) {
    const f32 d = wrapAngle(to - from);
    return wrapAngle(from + std::clamp(d, -maxStep, maxStep));
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
        s.remove_suffix(1);
    return s;
}

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    usize i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == ','))
            ++i;
        const usize b = i;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != ',')
            ++i;
        if (i > b)
            out.push_back(s.substr(b, i - b));
    }
    return out;
}

bool parseFloat(std::string_view s, f32& out) {
    if (!s.empty() && s.front() == '+')
        s.remove_prefix(1);
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

// "12", "-3", "~", "~4", "~-2"
bool parseCoord(std::string_view s, i32& out, bool& relative) {
    relative = !s.empty() && s.front() == '~';
    if (relative)
        s.remove_prefix(1);
    if (relative && s.empty()) {
        out = 0;
        return true;
    }
    f32 f = 0.0f;
    if (!parseFloat(s, f))
        return false;
    out = static_cast<i32>(std::floor(f));
    return true;
}

bool parseCell(const std::vector<std::string_view>& w, usize at, Command& c, std::string& error) {
    if (w.size() < at + 3) {
        error = "needs X Y Z";
        return false;
    }
    for (int k = 0; k < 3; ++k) {
        bool rel = false;
        if (!parseCoord(w[at + static_cast<usize>(k)], c.cell[k], rel)) {
            error = std::format("bad coordinate '{}'", w[at + static_cast<usize>(k)]);
            return false;
        }
        c.relative[k] = rel ? 1 : 0;
    }
    return true;
}

vec3 eyeOf(const Observation& obs) {
    const world::PlayerShape shape;
    const f32 eye = obs.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
    return obs.feet + vec3(0.0f, eye, 0.0f);
}

vec3 lookDir(f32 yaw, f32 pitch) {
    const f32 cp = std::cos(pitch);
    return {-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp};
}

// World-space horizontal direction -> move input (strafe, forward) for a view yaw.
vec2 toInput(vec2 dirXZ, f32 yaw) {
    const vec2 fwd(-std::sin(yaw), -std::cos(yaw));
    const vec2 right(std::cos(yaw), -std::sin(yaw));
    vec2 m(glm::dot(dirXZ, right), glm::dot(dirXZ, fwd));
    const f32 len = glm::length(m);
    if (len > 1.0f)
        m /= len;
    return m;
}

std::string cellText(ivec3 c) { return std::format("{} {} {}", c.x, c.y, c.z); }

} // namespace

std::string_view compass(f32 yaw) {
    static constexpr std::string_view kNames[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    const f32 h = headingDegrees(yaw);
    return kNames[static_cast<usize>(std::floor((h + 22.5f) / 45.0f)) % 8];
}

f32 headingDegrees(f32 yaw) {
    f32 h = std::fmod(-yaw * 180.0f / kPi, 360.0f);
    if (h < 0.0f)
        h += 360.0f;
    return h >= 359.95f ? 0.0f : h;
}

f32 yawToward(f32 dx, f32 dz) { return std::atan2(-dx, -dz); }

// ---- commands ----------------------------------------------------------------

std::optional<Command> parseCommand(std::string_view line, std::string& error) {
    error.clear();
    if (const usize hash = line.find('#'); hash != std::string_view::npos)
        line = line.substr(0, hash);
    line = trim(line);
    if (line.empty())
        return std::nullopt;
    const std::vector<std::string_view> w = words(line);
    Command c;
    c.text = std::string(line);
    const std::string_view verb = w[0];
    auto onOff = [&](CommandKind kind) -> std::optional<Command> {
        c.kind = kind;
        if (w.size() < 2 || (w[1] != "on" && w[1] != "off")) {
            error = "wants on or off";
            return std::nullopt;
        }
        c.value = w[1] == "on" ? 1.0f : 0.0f;
        return c;
    };
    if (verb == "goto" || verb == "go") {
        c.kind = CommandKind::Goto;
        if (!parseCell(w, 1, c, error))
            return std::nullopt;
    } else if (verb == "near") {
        c.kind = CommandKind::Near;
        if (!parseCell(w, 1, c, error))
            return std::nullopt;
        c.value = 3.0f;
        if (w.size() > 4 && (!parseFloat(w[4], c.value) || c.value <= 0.0f)) {
            error = "bad radius";
            return std::nullopt;
        }
    } else if (verb == "dig" && w.size() == 2) {
        return onOff(CommandKind::SetDig);
    } else if (verb == "pillar") {
        return onOff(CommandKind::SetPillar);
    } else if (verb == "dig" || verb == "place" || verb == "face") {
        c.kind = verb == "dig" ? CommandKind::Dig : verb == "place" ? CommandKind::Place : CommandKind::Face;
        if (!parseCell(w, 1, c, error))
            return std::nullopt;
    } else if (verb == "digdown") {
        c.kind = CommandKind::DigDown;
        c.value = 1.0f;
        if (w.size() > 1 && (!parseFloat(w[1], c.value) || c.value < 1.0f || c.value > 64.0f)) {
            error = "digdown wants a count 1-64";
            return std::nullopt;
        }
    } else if (verb == "look") {
        c.kind = CommandKind::Look;
        if (w.size() < 2 || !parseFloat(w[1], c.value) || (w.size() > 2 && !parseFloat(w[2], c.value2))) {
            error = "look wants YAW [PITCH] in degrees";
            return std::nullopt;
        }
    } else if (verb == "jump") {
        c.kind = CommandKind::Jump;
    } else if (verb == "wait") {
        c.kind = CommandKind::Wait;
        c.value = 1.0f;
        if (w.size() > 1 && (!parseFloat(w[1], c.value) || c.value < 0.0f)) {
            error = "wait wants seconds";
            return std::nullopt;
        }
    } else if (verb == "say") {
        c.kind = CommandKind::Say;
        c.text = std::string(trim(line.substr(3)));
    } else if (verb == "map") {
        c.kind = CommandKind::Map;
        c.value = 10.0f;
        if (w.size() > 1 && (!parseFloat(w[1], c.value) || c.value < 1.0f || c.value > 40.0f)) {
            error = "map wants a radius 1-40";
            return std::nullopt;
        }
    } else if (verb == "stop") {
        c.kind = CommandKind::Stop;
    } else {
        error = std::format("unknown command '{}'", verb);
        return std::nullopt;
    }
    return c;
}

// ---- agent -------------------------------------------------------------------

Agent::Agent(const world::BlockRegistry& registry, AgentConfig config)
    : m_registry(registry), m_config(config), m_allowDig(config.nav.allowDig),
      m_allowPillar(config.nav.allowPillar) {}

void Agent::enqueue(Command command) {
    if (command.kind == CommandKind::Stop) {
        stop();
        return;
    }
    m_queue.push_back(std::move(command));
}

bool Agent::enqueueScript(std::string_view script) {
    bool ok = true;
    u32 lineNo = 0;
    while (!script.empty()) {
        const usize nl = script.find('\n');
        const std::string_view line = script.substr(0, nl);
        script = nl == std::string_view::npos ? std::string_view{} : script.substr(nl + 1);
        ++lineNo;
        std::string error;
        if (auto c = parseCommand(line, error))
            enqueue(std::move(*c));
        else if (!error.empty()) {
            m_events.push_back({m_time, "error", std::format("line {}: {}: {}", lineNo, error, trim(line)), {}});
            ok = false;
        }
    }
    return ok;
}

void Agent::stop() {
    m_queue.clear();
    m_current.reset();
    m_route.clear();
    m_manoeuvre = {};
    m_events.push_back({m_time, "done", "stop: cleared every command", {}});
}

std::vector<AgentEvent> Agent::takeEvents() {
    std::vector<AgentEvent> out;
    out.swap(m_events);
    return out;
}

void Agent::event(std::string_view kind, std::string text, const Observation& obs) {
    m_events.push_back({m_time, std::string(kind), std::move(text), obs.feet});
}

std::string Agent::status() const {
    if (!m_current)
        return m_queue.empty() ? "idle" : std::format("{} queued", m_queue.size());
    std::string s = m_current->text;
    if (!m_route.empty() && m_routeIndex < m_route.size())
        s += std::format(": step {}/{} {}{}", m_routeIndex + 1, m_route.size(), moveName(m_route[m_routeIndex].kind),
                         m_routeComplete ? "" : " (partial route)");
    if (m_recoveries > 0)
        s += std::format(", recovering ({})", m_recoveries);
    if (!m_queue.empty())
        s += std::format(", {} queued", m_queue.size());
    return s;
}

void Agent::begin(Command cmd, const Observation& obs) {
    const ivec3 here = feetCell(obs.feet);
    for (int k = 0; k < 3; ++k)
        if (cmd.relative[k])
            cmd.cell[k] += here[k];
    if (cmd.relative != ivec3(0))
        cmd.text += std::format(" (= {})", cellText(cmd.cell));
    m_current = std::move(cmd);
    m_commandStart = m_time;
    m_route.clear();
    m_routeIndex = 0;
    m_plannedAt = -1e9;
    m_recoveries = 0;
    m_failedPlans = 0;
    m_forceDig = false;
    m_manoeuvre = {};
    m_bestDistance = 1e9f;
    m_bestGoalDistance = 1e9f;
    m_lastProgress = m_time;
    m_clicks = 0;
    m_digging = false;
    m_lastClick = -1e9;
    m_goal = m_current->cell;
    m_goalOptions = m_config.nav;
    m_goalOptions.allowDig = m_allowDig;
    m_goalOptions.allowPillar = m_allowPillar;
    m_goalOptions.goalRadius = 0.0f;
    m_goalOptions.goalFromEye = false;
    switch (m_current->kind) {
    case CommandKind::Near:
        m_goalOptions.goalRadius = m_current->value;
        break;
    case CommandKind::Dig:
    case CommandKind::Place:
        m_goalOptions.goalRadius = m_config.reach - 0.5f;
        m_goalOptions.goalFromEye = true;
        break;
    case CommandKind::DigDown:
        m_remaining = static_cast<u32>(m_current->value);
        break;
    case CommandKind::Look:
        m_wantYaw = wrapAngle(-m_current->value * kPi / 180.0f);
        m_wantPitch = std::clamp(m_current->value2 * kPi / 180.0f, -kMaxPitch, kMaxPitch);
        break;
    default:
        break;
    }
    event("start", m_current->text, obs);
}

void Agent::finish(bool ok, std::string_view why, const Observation& obs) {
    if (!m_current)
        return;
    if (ok)
        ++m_stats.commandsDone;
    else
        ++m_stats.commandsFailed;
    event(ok ? "done" : "failed",
          std::format("{}{}{} ({:.1f} s)", m_current->text, why.empty() ? "" : ": ", why, m_time - m_commandStart), obs);
    m_current.reset();
    m_route.clear();
    m_routeIndex = 0;
    m_manoeuvre = {};
}

bool Agent::aimAt(const Observation& obs, vec3 point, f32 tolerance) {
    const vec3 d = point - eyeOf(obs);
    const f32 horiz = std::sqrt(d.x * d.x + d.z * d.z);
    if (horiz > 0.05f)
        m_wantYaw = yawToward(d.x, d.z);
    m_wantPitch = std::clamp(std::atan2(d.y, horiz), -kMaxPitch, kMaxPitch);
    return std::abs(wrapAngle(m_yaw - m_wantYaw)) < tolerance + (horiz <= 0.05f ? 10.0f : 0.0f) &&
           std::abs(m_pitch - m_wantPitch) < tolerance;
}

bool Agent::breakBlock(const world::World& world, const Observation& obs, ivec3 block, Action& a) {
    const TerrainView t(world, m_registry);
    if (t.passable(block)) {
        if (m_clicks > 0)
            ++m_stats.blocksBroken;
        m_clicks = 0;
        return true;
    }
    a.move = vec2(0.0f);
    const bool aimed = aimAt(obs, vec3(block) + vec3(0.5f), 0.08f);
    if (!aimed || m_time - m_lastClick < 0.2)
        return false;
    const std::optional<world::RayHit> hit = world.raycast({eyeOf(obs), lookDir(m_yaw, m_pitch)}, m_config.reach + 1.0f);
    if (!hit)
        return false;
    if (hit->block != block && !t.diggable(hit->block) && t.at(hit->block) != Terrain::Open)
        return false; // something unbreakable is in the way; recovery will move us
    a.breakBlock = true;
    m_lastClick = m_time;
    ++m_clicks;
    m_lastProgress = m_time;
    return false;
}

std::string Agent::describeSpot(const world::World& world, const Observation& obs) const {
    const TerrainView t(world, m_registry);
    const ivec3 c = feetCell(obs.feet);
    std::string s = std::format("at {:.1f} {:.1f} {:.1f} (cell {})", obs.feet.x, obs.feet.y, obs.feet.z, cellText(c));
    if (obs.immersion.eyes)
        s += std::format(", under water (breath {:.1f} s)", static_cast<f32>(obs.breath) / 30.0f);
    else if (obs.immersion.waist)
        s += ", swimming";
    else if (obs.immersion.feet)
        s += ", wading";
    else
        s += std::format(", on {}", blockName(world, m_registry, c - kUpCell));
    // Wall heights around: how many blocks up from the feet are not passable.
    static constexpr ivec3 kSides[4] = {{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
    static constexpr std::string_view kSideNames[4] = {"N", "E", "S", "W"};
    i32 enclosed = 0;
    std::string walls;
    for (int i = 0; i < 4; ++i) {
        i32 h = 0;
        while (h < 4 && !t.passable(c + kSides[i] + ivec3(0, h, 0)))
            ++h;
        if (h >= 2)
            ++enclosed;
        walls += std::format(" {}{}", kSideNames[i], h);
    }
    s += ", walls" + walls;
    if (enclosed == 4)
        s += " (in a hole)";
    if (!m_route.empty() && m_routeIndex < m_route.size())
        s += std::format(", next step {} to {}", moveName(m_route[m_routeIndex].kind),
                         cellText(m_route[m_routeIndex].cell));
    return s;
}

bool Agent::plan(const world::World& world, const Observation& obs, ivec3 goal, const NavOptions& opt) {
    const TerrainView t(world, m_registry);
    const ivec3 start = standingCell(t, obs.feet);
    NavOptions o = opt;
    if (m_forceDig)
        o.allowDig = true;
    // A goal given as the ground block itself (or a little off) means "stand there".
    if (o.goalRadius <= 0.0f && world.hasChunk(world::chunkOf(goal)) && !t.standable(goal)) {
        for (i32 dy : {1, 2, -1, 3, -2, 4, -3})
            if (t.standable(goal + ivec3(0, dy, 0))) {
                event("plan", std::format("goal {} is not standable; using {}", cellText(goal),
                                          cellText(goal + ivec3(0, dy, 0))),
                      obs);
                goal += ivec3(0, dy, 0);
                m_goal = goal;
                break;
            }
    }
    NavResult r = m_nav.find(t, start, goal, o);
    m_plannedAt = m_time;
    m_route = std::move(r.steps);
    m_routeIndex = 0;
    m_routeComplete = r.complete;
    m_bestDistance = 1e9f;
    return !m_route.empty();
}

void Agent::recover(const world::World& world, const Observation& obs) {
    ++m_stats.stuck;
    ++m_recoveries;
    const std::string where = describeSpot(world, obs);
    if (m_recoveries > m_config.maxRecoveries) {
        finish(false, std::format("stuck {} times without progress, {}", m_recoveries - 1, where), obs);
        return;
    }
    // Direction to the next waypoint, as input.
    vec2 toward(0.0f, 1.0f);
    if (!m_route.empty() && m_routeIndex < m_route.size()) {
        const vec3 d = vec3(m_route[m_routeIndex].cell) + vec3(0.5f, 0.0f, 0.5f) - obs.feet;
        if (glm::length(vec2(d.x, d.z)) > 0.05f)
            toward = toInput(glm::normalize(vec2(d.x, d.z)), m_yaw);
    }
    const bool wet = obs.immersion.waist || obs.immersion.eyes;
    Manoeuvre m;
    std::string what;
    switch ((m_recoveries - 1) % 6) {
    case 0:
        m = {m_time + 0.6, toward, true};
        what = "jump toward the next waypoint";
        break;
    case 1:
        if (wet) {
            m = {m_time + 1.0, toward, true, false, 0.6f, true};
            what = "swim up toward the surface and push at the ledge";
        } else {
            m = {m_time + 0.5, -toward, false};
            what = "back off, then replan";
        }
        break;
    case 2:
        m_forceDig = true;
        m = {m_time + 0.1, vec2(0.0f), false};
        what = "replan allowing digging";
        break;
    case 3:
        m = {m_time + 0.5, vec2(-toward.y, toward.x), true};
        what = "strafe left and jump";
        break;
    case 4:
        m = {m_time + 0.5, vec2(toward.y, -toward.x), true};
        what = "strafe right and jump";
        break;
    default:
        m = {m_time + 0.7, -toward, true};
        what = "back off with a jump, then replan";
        break;
    }
    m_manoeuvre = m;
    m_route.clear(); // replan after the manoeuvre
    m_bestDistance = 1e9f;
    m_lastProgress = m.until;
    event("stuck", std::format("{}; trying: {}", where, what), obs);
}

void Agent::doGoto(const world::World& world, const Observation& obs, f32 dt, Action& a) {
    (void)dt;
    const TerrainView t(world, m_registry);
    const ivec3 cell = standingCell(t, obs.feet);
    const bool wet = obs.immersion.waist || obs.immersion.eyes;

    // Arrived?
    bool arrived = false;
    if (m_goalOptions.goalRadius > 0.0f) {
        const vec3 eye = eyeOf(obs);
        const vec3 closest = glm::clamp(eye, vec3(m_goal), vec3(m_goal) + vec3(1.0f));
        const f32 dist = m_goalOptions.goalFromEye ? glm::distance(eye, closest) : glm::distance(vec3(cell), vec3(m_goal));
        arrived = dist <= m_goalOptions.goalRadius && (obs.onGround || wet);
    } else {
        const vec3 centre = vec3(m_goal) + vec3(0.5f, 0.0f, 0.5f);
        const f32 horiz = glm::length(vec2(centre.x - obs.feet.x, centre.z - obs.feet.z));
        // Swimming, the feet float a little off the cell: close enough is
        // within a metre of a water goal, or under an air-over-water goal.
        const f32 slack = t.at(m_goal) == Terrain::Water ? 0.9f : 1.5f;
        arrived = cell == m_goal ? horiz < 0.45f && (obs.onGround || wet)
                                 : horiz < 0.45f && wet && std::abs(obs.feet.y - centre.y) < slack;
    }
    if (arrived) {
        m_needWalk = false;
        m_route.clear();
        return;
    }
    m_needWalk = true;

    if (m_time < m_manoeuvre.until) {
        a.move = m_manoeuvre.move;
        a.jump = m_manoeuvre.jump;
        a.crouch = m_manoeuvre.crouch;
        if (m_manoeuvre.setPitch)
            m_wantPitch = m_manoeuvre.pitch;
        return;
    }

    const bool midStep = !m_route.empty() && m_routeIndex < m_route.size() &&
                         (m_route[m_routeIndex].kind == MoveKind::Dig || m_route[m_routeIndex].kind == MoveKind::Pillar);
    if (m_route.empty() || m_routeIndex >= m_route.size() ||
        (m_time - m_plannedAt > m_config.replanSeconds && !midStep)) {
        const bool hadRoute = !m_route.empty();
        if (!plan(world, obs, m_goal, m_goalOptions)) {
            if (!obs.onGround && !wet)
                return; // in the air: plan again once we land
            ++m_failedPlans;
            if (m_failedPlans >= 4) {
                finish(false, std::format("no route from {}", describeSpot(world, obs)), obs);
                return;
            }
            if (m_failedPlans == 1 || !hadRoute)
                recover(world, obs);
            return;
        }
        m_failedPlans = 0;
    }

    NavStep& step = m_route[m_routeIndex];
    auto advance = [&] {
        ++m_routeIndex;
        m_bestDistance = 1e9f;
        m_lastProgress = m_time;
        // Only real headway toward the goal earns back the recovery budget, so
        // circling between the same waypoints still ends in a clear failure.
        const f32 toGoal = glm::distance(obs.feet, vec3(m_goal) + vec3(0.5f, 0.0f, 0.5f));
        if (toGoal < m_bestGoalDistance - 1.0f) {
            m_bestGoalDistance = toGoal;
            m_recoveries = 0;
            m_forceDig = false;
        }
    };

    // The world changed under the route (a block placed, water flowed): replan.
    if ((step.kind == MoveKind::Walk || step.kind == MoveKind::Jump || step.kind == MoveKind::Swim ||
         step.kind == MoveKind::Drop) &&
        !t.standable(step.cell)) {
        m_route.clear();
        return;
    }

    if (step.kind == MoveKind::Dig) {
        for (u8 i = 0; i < step.digCount; ++i)
            if (!t.passable(step.digs[i])) {
                breakBlock(world, obs, step.digs[i], a);
                if (m_clicks > 12) {
                    m_clicks = 0;
                    recover(world, obs);
                }
                if (m_time - m_lastProgress > m_config.stuckSeconds * 3.0f)
                    recover(world, obs);
                return;
            }
    }

    if (step.kind == MoveKind::Pillar) {
        const ivec3 base = step.cell - kUpCell; // where we stand, and where the block goes
        const vec3 centre = vec3(base) + vec3(0.5f, 0.0f, 0.5f);
        const vec2 off(centre.x - obs.feet.x, centre.z - obs.feet.z);
        if (glm::length(off) > 0.15f)
            a.move = toInput(off * 2.0f, m_yaw) * 0.6f;
        m_wantPitch = -kMaxPitch;
        if (t.at(base) == Terrain::Open) {
            if (obs.onGround && glm::length(off) < 0.3f)
                a.jump = true;
            // A 30 Hz jump peaks about 1.01 m up: place while the feet are just above the new block.
            if (obs.feet.y >= static_cast<f32>(base.y) + 1.004f && std::abs(m_pitch + kMaxPitch) < 0.1f &&
                m_time - m_lastClick > 0.12) {
                a.placeBlock = true;
                m_lastClick = m_time;
                ++m_clicks;
            }
            if (m_clicks > 10) {
                m_clicks = 0;
                event("plan", "pillar: could not place a block (nothing selected?); digging instead", obs);
                m_allowPillar = false;
                m_goalOptions.allowPillar = false;
                m_route.clear();
            }
        } else if (obs.onGround && obs.feet.y >= static_cast<f32>(step.cell.y) - 0.1f) {
            ++m_stats.blocksPlaced;
            m_clicks = 0;
            advance();
        }
        if (m_time - m_lastProgress > m_config.stuckSeconds * 4.0f)
            recover(world, obs);
        return;
    }

    // Walk, jump, drop or swim toward the waypoint centre.
    const vec3 target = vec3(step.cell) + vec3(0.5f, 0.0f, 0.5f);
    const vec3 d = target - obs.feet;
    const f32 horiz = glm::length(vec2(d.x, d.z));
    const bool last = m_routeIndex + 1 == m_route.size();
    if (horiz > 0.2f) {
        m_wantYaw = yawToward(d.x, d.z);
        const f32 speed = last ? std::clamp(horiz * 1.5f, 0.3f, 1.0f) : 1.0f;
        a.move = toInput(glm::normalize(vec2(d.x, d.z)), m_yaw) * speed;
    }
    // Sprint along straight dry stretches.
    a.sprint = !wet && horiz > 3.0f && step.kind == MoveKind::Walk;
    const bool higher = step.cell.y > cell.y;
    if (wet) {
        // Swim at the surface, climb out over ledges, dive only toward water below.
        const bool targetWet = t.at(step.cell) == Terrain::Water;
        if (higher || !targetWet)
            a.jump = true; // swim up, and climb out over the ledge
        else if (step.cell.y < cell.y)
            a.crouch = true; // dive
        m_wantPitch = std::clamp(std::atan2(d.y + 0.3f, std::max(horiz, 0.3f)), -1.0f, 0.6f);
    } else {
        if (higher && horiz < 1.7f)
            a.jump = obs.onGround;
        m_wantPitch = -0.12f;
    }

    // Reached the waypoint?
    const f32 tol = last ? 0.3f : 0.45f;
    const bool levelOk = wet ? std::abs(d.y) < 1.6f : obs.feet.y >= static_cast<f32>(step.cell.y) - 0.3f;
    if (horiz < tol && levelOk && (obs.onGround || wet || step.kind == MoveKind::Drop)) {
        advance();
        return;
    }
    // Progress toward it.
    const f32 dist = glm::length(d);
    if (dist < m_bestDistance - 0.1f) {
        m_bestDistance = dist;
        m_lastProgress = m_time;
    }
    if (m_time - m_lastProgress > m_config.stuckSeconds)
        recover(world, obs);
}

void Agent::doDig(const world::World& world, const Observation& obs, Action& a) {
    const ivec3 target = m_current->cell;
    const TerrainView t(world, m_registry);
    if (t.passable(target)) {
        if (m_clicks > 0)
            ++m_stats.blocksBroken;
        finish(true, "", obs);
        return;
    }
    if (!t.diggable(target)) {
        finish(false, std::format("{} at {} cannot be dug", blockName(world, m_registry, target), cellText(target)), obs);
        return;
    }
    const vec3 eye = eyeOf(obs);
    const f32 dist = glm::distance(eye, glm::clamp(eye, vec3(target), vec3(target) + vec3(1.0f)));
    if (dist > m_config.reach) {
        doGoto(world, obs, 0.0f, a);
        return;
    }
    m_route.clear();
    breakBlock(world, obs, target, a);
    if (m_clicks > 15)
        finish(false, std::format("clicked {} times and {} is still there", m_clicks, cellText(target)), obs);
}

void Agent::doPlace(const world::World& world, const Observation& obs, Action& a) {
    const ivec3 target = m_current->cell;
    const TerrainView t(world, m_registry);
    if (!t.passable(target) && t.at(target) != Terrain::Water) {
        ++m_stats.blocksPlaced;
        finish(true, "", obs);
        return;
    }
    const vec3 eye = eyeOf(obs);
    const f32 dist = glm::distance(eye, glm::clamp(eye, vec3(target), vec3(target) + vec3(1.0f)));
    if (dist > m_config.reach) {
        doGoto(world, obs, 0.0f, a);
        return;
    }
    m_route.clear();
    if (world::overlapsVoxel(world::playerBounds({obs.feet}), target)) {
        // Standing in the way: step off toward the side away from the target.
        const vec3 away = obs.feet - (vec3(target) + vec3(0.5f));
        const vec2 dir = glm::length(vec2(away.x, away.z)) > 0.05f ? glm::normalize(vec2(away.x, away.z)) : vec2(1, 0);
        a.move = toInput(dir, m_yaw);
        return;
    }
    static constexpr ivec3 kFaces[6] = {{0, -1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, 1, 0}};
    for (const ivec3& f : kFaces) {
        const ivec3 n = target + f;
        if (!t.supports(n) && t.at(n) != Terrain::Tall)
            continue;
        const vec3 facePoint = vec3(target) + vec3(0.5f) + vec3(f) * 0.49f;
        const auto hit = world.raycast({eye, glm::normalize(facePoint - eye)}, m_config.reach + 1.0f);
        if (!hit || hit->block != n || hit->block + hit->normal != target)
            continue; // that face is hidden from here; try another
        if (aimAt(obs, facePoint, 0.05f) && m_time - m_lastClick > 0.25) {
            const auto now = world.raycast({eye, lookDir(m_yaw, m_pitch)}, m_config.reach + 1.0f);
            if (now && now->block + now->normal == target) {
                a.placeBlock = true;
                m_lastClick = m_time;
                if (++m_clicks > 10)
                    finish(false, "placed 10 times and nothing appeared (no block selected?)", obs);
            }
        }
        return;
    }
    finish(false, std::format("nothing to place {} against from here", cellText(target)), obs);
}

void Agent::doDigDown(const world::World& world, const Observation& obs, Action& a) {
    const TerrainView t(world, m_registry);
    if (m_digging && t.passable(m_digTarget)) { // the last one is gone
        m_digging = false;
        m_clicks = 0;
        ++m_stats.blocksBroken;
        --m_remaining;
    }
    const ivec3 below = feetCell(obs.feet) - kUpCell;
    if (m_remaining == 0) {
        if ((obs.onGround && !t.passable(below)) || obs.immersion.waist)
            finish(true, "", obs);
        return;
    }
    if (t.passable(below) || !obs.onGround)
        return; // still falling into the last one
    if (!t.diggable(below)) {
        finish(false, std::format("{} below cannot be dug", blockName(world, m_registry, below)), obs);
        return;
    }
    // Stand in the middle so we drop straight into the hole.
    const vec3 centre = vec3(feetCell(obs.feet)) + vec3(0.5f, 0.0f, 0.5f);
    const vec2 off(centre.x - obs.feet.x, centre.z - obs.feet.z);
    if (glm::length(off) > 0.2f) {
        a.move = toInput(off * 2.0f, m_yaw) * 0.5f;
        return;
    }
    m_digging = true;
    m_digTarget = below;
    breakBlock(world, obs, below, a);
    if (m_clicks > 15)
        finish(false, std::format("clicked {} times and {} is still there", m_clicks, cellText(below)), obs);
}

Action Agent::step(const world::World& world, const Observation& obs, f32 dt) {
    m_time += static_cast<f64>(dt);
    if (!m_lookInit) {
        m_lookInit = true;
        m_yaw = m_wantYaw = obs.yaw;
        m_pitch = m_wantPitch = obs.pitch;
    }
    if (obs.immersion.waist || obs.immersion.eyes)
        m_stats.secondsInWater += dt;

    Action a;
    if (!m_current && !m_queue.empty()) {
        Command c = std::move(m_queue.front());
        m_queue.pop_front();
        begin(std::move(c), obs);
    }
    if (m_current && m_time - m_commandStart > static_cast<f64>(m_config.commandTimeout))
        finish(false, std::format("timed out, {}", describeSpot(world, obs)), obs);

    if (m_current) {
        switch (m_current->kind) {
        case CommandKind::Goto:
        case CommandKind::Near:
            doGoto(world, obs, dt, a);
            if (m_current && !m_needWalk)
                finish(true, std::format("arrived at {:.1f} {:.1f} {:.1f}", obs.feet.x, obs.feet.y, obs.feet.z), obs);
            break;
        case CommandKind::Dig:
            doDig(world, obs, a);
            break;
        case CommandKind::Place:
            doPlace(world, obs, a);
            break;
        case CommandKind::DigDown:
            doDigDown(world, obs, a);
            break;
        case CommandKind::Look:
            if (std::abs(wrapAngle(m_yaw - m_wantYaw)) < 0.02f && std::abs(m_pitch - m_wantPitch) < 0.02f)
                finish(true, "", obs);
            break;
        case CommandKind::Face:
            if (aimAt(obs, vec3(m_current->cell) + vec3(0.5f), 0.02f))
                finish(true, "", obs);
            break;
        case CommandKind::Jump:
            a.jump = m_time - m_commandStart < 0.1;
            if (m_time - m_commandStart > 0.3 && (obs.onGround || obs.immersion.waist))
                finish(true, "", obs);
            break;
        case CommandKind::Wait:
            if (m_time - m_commandStart >= static_cast<f64>(m_current->value))
                finish(true, "", obs);
            break;
        case CommandKind::Say:
            event("say", m_current->text, obs);
            m_current.reset();
            ++m_stats.commandsDone;
            break;
        case CommandKind::Map:
            event("map", asciiMap(world, m_registry, obs.feet, static_cast<i32>(m_current->value)), obs);
            m_current.reset();
            ++m_stats.commandsDone;
            break;
        case CommandKind::SetDig:
            m_allowDig = m_current->value > 0.5f;
            finish(true, "", obs);
            break;
        case CommandKind::SetPillar:
            m_allowPillar = m_current->value > 0.5f;
            finish(true, "", obs);
            break;
        case CommandKind::Stop:
            stop();
            break;
        }
    }

    // Out of air: whatever we were doing, get to the surface.
    if (obs.immersion.eyes && obs.breath < 150) {
        a.jump = true;
        a.crouch = false;
        m_wantPitch = std::max(m_wantPitch, 0.5f);
    }

    const f32 maxTurn = m_config.turnRate * dt;
    m_yaw = approach(m_yaw, m_wantYaw, maxTurn);
    m_pitch = std::clamp(m_pitch + std::clamp(m_wantPitch - m_pitch, -maxTurn, maxTurn), -kMaxPitch, kMaxPitch);
    a.yaw = m_yaw;
    a.pitch = m_pitch;
    return a;
}

} // namespace dc::agent
