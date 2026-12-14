#pragma once
// A player-controlling agent: takes text commands ("goto 40 12 -8", "dig 3 11
// 5", "look 90 -20"), plans routes over the voxel grid (nav.hpp), turns them
// into the same inputs a person gives (move, look, jump, crouch, break,
// place) and notices when it stops making progress. When stuck it works
// through recoveries (jump, swim up, back off, replan with digging, pillar
// up) and reports each one as an event with the exact position, so a run
// can say where and why it got stuck.
//
// The agent never touches the world: it reads it and outputs an Action.
// Drivers turn the Action into input: AgentInput (game/client) for the real
// game window, SimDriver (sim_driver.hpp) for headless runs and tests.
//
// Commands (one per line; '#' starts a comment; '~' makes a coordinate
// relative to the player's current cell, e.g. "goto ~10 ~ ~-4"):
//   goto X Y Z        walk/swim/climb/dig to the cell whose feet are at X Y Z
//   near X Y Z [R]    go until within R metres (default 3) of X Y Z
//   dig X Y Z         break the block at X Y Z (walks into reach first)
//   place X Y Z       place the selected block at X Y Z (walks into reach first)
//   digdown N         dig straight down N blocks
//   look YAW PITCH    face a compass heading in degrees (0 = north = -Z,
//                     90 = east = +X) and pitch (degrees, + = up)
//   face X Y Z        look at a point
//   jump              one jump
//   wait SECONDS      stand still
//   say TEXT          print TEXT as an event (marks a point in the log)
//   map [R]           print a top-down map of radius R (default 10) as an event
//   dig on|off        allow the planner to dig through blocks (default on)
//   pillar on|off     allow placing blocks underneath to climb (default on)
//   stop              drop the current and every queued command

#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/world.hpp"
#include "nav.hpp"

namespace dc::agent {

// What the agent knows about its player this step.
struct Observation {
    vec3 feet{0.0f};
    vec3 velocity{0.0f};
    f32 yaw = 0.0f;   // radians, dc/core/types.hpp convention (0 = -Z, + turns toward -X)
    f32 pitch = 0.0f; // radians, + = up
    bool onGround = false;
    bool crouching = false;
    world::Immersion immersion;
    u16 health = 20;
    u16 maxHealth = 20;
    u16 breath = 300; // ticks of air left (30 per second)
    u32 deaths = 0;
    // Day and night (dc/world/day_cycle.hpp): time of day, < 0 = no cycle;
    // day counts whole days since the world began.
    f32 timeOfDay = -1.0f;
    u32 day = 0;
};

// What the agent does this step. yaw/pitch are absolute; drivers turn them
// into look deltas where the input wants those.
struct Action {
    vec2 move{0.0f}; // x = strafe right, y = forward
    f32 yaw = 0.0f;
    f32 pitch = 0.0f;
    bool jump = false;
    bool crouch = false;
    bool sprint = false;
    bool breakBlock = false; // press Break this step (at the crosshair)
    bool placeBlock = false; // press Place this step
};

enum class CommandKind : u8 { Goto, Near, Dig, Place, DigDown, Look, Face, Jump, Wait, Say, Map, SetDig, SetPillar, Stop };

struct Command {
    CommandKind kind = CommandKind::Wait;
    ivec3 cell{0};        // Goto, Near, Dig, Place, Face
    ivec3 relative{0};    // per axis: 1 = cell[axis] is relative to the player's cell when the command starts
    f32 value = 0.0f;     // Near radius, Wait seconds, Look yaw (degrees), DigDown count, Map radius, Set on/off
    f32 value2 = 0.0f;    // Look pitch (degrees)
    std::string text;     // Say, and the original line
};

// Parses one line. Empty lines and comments give nullopt with an empty error.
std::optional<Command> parseCommand(std::string_view line, std::string& error);

struct AgentEvent {
    f64 time = 0.0;        // agent seconds since start
    std::string kind;      // start, done, arrived, stuck, recover, failed, say, map, plan, error, danger
    std::string text;
    vec3 feet{0.0f};
};

struct AgentConfig {
    f32 reach = 4.5f;          // metres from the eye for dig/place (server allows 6)
    f32 stuckSeconds = 1.25f;  // no progress toward the next waypoint for this long = stuck
    u32 maxRecoveries = 8;     // recoveries without reaching a waypoint before a command fails
    f32 turnRate = 8.0f;       // radians per second the view may turn
    f32 replanSeconds = 4.0f;  // refresh the route this often while walking
    f32 commandTimeout = 240.0f; // seconds before any one command gives up
    NavOptions nav;
};

class Agent {
public:
    explicit Agent(const world::BlockRegistry& registry, AgentConfig config = {});

    void enqueue(Command command);
    // Parses and queues every line of a script; returns false (and reports an
    // "error" event per bad line) if any line was invalid.
    bool enqueueScript(std::string_view script);
    void stop();

    // True with no current command and nothing queued.
    bool idle() const { return !m_current && m_queue.empty(); }

    Action step(const world::World& world, const Observation& obs, f32 dt);

    // Events since the last call, oldest first.
    std::vector<AgentEvent> takeEvents();

    // One line on what the agent is doing ("goto 12 64 -3: step 4/17 jump").
    std::string status() const;
    // The current route (empty when not walking).
    const std::vector<NavStep>& route() const { return m_route; }
    usize routeIndex() const { return m_routeIndex; }

    // Totals since start, for reports.
    struct Stats {
        u32 commandsDone = 0;
        u32 commandsFailed = 0;
        u32 stuck = 0;       // times stuck detection fired
        u32 blocksBroken = 0;
        u32 blocksPlaced = 0;
        f32 secondsInWater = 0.0f;
    };
    const Stats& stats() const { return m_stats; }
    f64 time() const { return m_time; }

private:
    struct Manoeuvre {
        f64 until = 0.0;
        vec2 move{0.0f};
        bool jump = false;
        bool crouch = false;
        f32 pitch = 0.0f;
        bool setPitch = false;
    };

    void begin(Command cmd, const Observation& obs);
    void finish(bool ok, std::string_view why, const Observation& obs);
    void event(std::string_view kind, std::string text, const Observation& obs);

    // Per-command behaviour; each fills `a` and may finish the command.
    void doGoto(const world::World& world, const Observation& obs, f32 dt, Action& a);
    void doDig(const world::World& world, const Observation& obs, Action& a);
    void doPlace(const world::World& world, const Observation& obs, Action& a);
    void doDigDown(const world::World& world, const Observation& obs, Action& a);

    bool plan(const world::World& world, const Observation& obs, ivec3 goal, const NavOptions& opt);
    void recover(const world::World& world, const Observation& obs);
    // Aims at `point`; returns true when the view is on it.
    bool aimAt(const Observation& obs, vec3 point, f32 tolerance = 0.06f);
    // Taps Break at most every m_clickInterval while aimed at `block`; true once it is gone.
    bool breakBlock(const world::World& world, const Observation& obs, ivec3 block, Action& a);
    std::string describeSpot(const world::World& world, const Observation& obs) const;

    const world::BlockRegistry& m_registry;
    AgentConfig m_config;
    Navigator m_nav;

    std::deque<Command> m_queue;
    std::optional<Command> m_current;
    std::vector<AgentEvent> m_events;
    Stats m_stats;
    f64 m_time = 0.0;
    f64 m_commandStart = 0.0;

    // Look: where we want to face (approached at turnRate) and where we face now.
    f32 m_wantYaw = 0.0f, m_wantPitch = 0.0f;
    f32 m_yaw = 0.0f, m_pitch = 0.0f;
    bool m_lookInit = false;

    // Goto state.
    ivec3 m_goal{0};
    NavOptions m_goalOptions;
    std::vector<NavStep> m_route;
    usize m_routeIndex = 0;
    bool m_routeComplete = false;
    f64 m_plannedAt = -1e9;
    f32 m_bestDistance = 1e9f;
    f32 m_bestGoalDistance = 1e9f;
    f64 m_lastProgress = 0.0;
    u32 m_recoveries = 0;
    u32 m_failedPlans = 0;
    Manoeuvre m_manoeuvre;
    bool m_forceDig = false;

    // Dig/place state.
    f64 m_lastClick = -1e9;
    u32 m_clicks = 0;
    u32 m_remaining = 0; // DigDown blocks left
    bool m_digging = false;
    ivec3 m_digTarget{0};
    bool m_needWalk = false;

    bool m_allowDig = true;
    bool m_allowPillar = true;
};

// Compass name of a yaw ("N", "NE", ...) and the heading in degrees
// clockwise from north (-Z) in [0, 360).
std::string_view compass(f32 yaw);
f32 headingDegrees(f32 yaw);
// Yaw that faces along (dx, dz).
f32 yawToward(f32 dx, f32 dz);

} // namespace dc::agent
