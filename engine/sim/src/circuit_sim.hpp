#pragma once
// Server-side circuits (private to dc::sim; rules in dc/world/circuits.hpp and
// docs/circuits.md). Event driven: only cells near a change are looked at.
//
// Each tick:
//   1. Buttons whose time is up spring back; pressure plates follow the bodies
//      (players, creatures, items) standing on them.
//   2. Logic blocks due this tick re-read their inputs and switch their output.
//   3. Cells marked dirty since the last tick: blocks left without the floor
//      under them break, broken pistons tidy up, every wire network touching
//      a dirty cell is re-powered, and the things those networks and cells
//      touch (lamps, doors, pistons, hoppers) follow their power; logic blocks
//      touching them are scheduled logicDelayTicks ahead.
// Every block this changes is written to the world and appended to the edits
// (cause kInvalidPlayer). Changes this makes that can feed other circuits
// (logic outputs, switches, moved blocks) are looked at on the next tick, so
// one tick never loops. Given the same world and edits the result is the same
// on every run: dirty cells are processed in sorted order.

#include <functional>
#include <map>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dc/net/protocol.hpp"
#include "dc/world/circuits.hpp"
#include "dc/world/doors.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/world.hpp"

namespace dc::sim {

struct CircuitParams {
    u32 logicDelayTicks = 3;   // 0.1 s at 30 Hz
    u32 buttonTicks = 30;      // a button stays pressed 1 s
    u32 plateHoldTicks = 10;   // a plate stays pressed this long after the last body leaves
    u32 maxNetworkWires = 20000;
};

// What the sim does for the circuits (blocks it knows more about).
struct CircuitHooks {
    // Blocks a piston must not move (containers, signs, beds, spawners ...).
    std::function<bool(ivec3, world::BlockId)> immovable;
    // A block crushed by a piston or left without a floor: break it, dropping its item.
    std::function<void(ivec3, world::BlockId)> breakBlock;
    // Open (true) or close the door whose half is at the voxel (both halves).
    std::function<void(ivec3, bool)> setDoor;
    // Blocks moved by a piston one step along `dir` into these cells:
    // players there move along.
    std::function<void(std::span<const ivec3>, ivec3)> pushBodies;
};

struct CircuitVoxelHash {
    usize operator()(ivec3 v) const {
        return static_cast<usize>(static_cast<u32>(v.x) * 73856093u ^ static_cast<u32>(v.y) * 19349663u ^
                                  static_cast<u32>(v.z) * 83492791u);
    }
};

struct VoxelLess {
    bool operator()(ivec3 a, ivec3 b) const {
        if (a.y != b.y) return a.y < b.y;
        if (a.z != b.z) return a.z < b.z;
        return a.x < b.x;
    }
};

class CircuitSim {
public:
    explicit CircuitSim(const world::BlockRegistry& registry, CircuitParams params = {});

    bool enabled() const { return m_table.valid(); }
    const world::CircuitTable& table() const { return m_table; }
    CircuitParams& params() { return m_params; }

    // A block changed at `v` (any cause but this sim's own edits).
    void onBlockChanged(ivec3 v);
    // A chunk joined the world: every circuit block in it is looked at.
    void onChunkLoaded(const world::World& world, world::ChunkCoord c);
    void onChunkUnloaded(world::ChunkCoord c);

    // Right-click on a circuit block: the block it becomes (lever thrown,
    // button pressed, logic block's next mode), or kInvalidBlock if using it
    // does nothing.
    world::BlockId used(world::BlockId block) const;

    void step(world::World& world, net::Tick now, std::span<const world::Aabb> bodies, const CircuitHooks& hooks,
              std::vector<net::BlockEdit>& edits);

    // Whether the thing at `v` (lamp, door half, piston, hopper ...) has power now.
    bool powered(const world::World& world, ivec3 v) const;
    // Hoppers known to the sim (placed or loaded) and whether power locks them.
    const std::set<ivec3, VoxelLess>& hoppers() const { return m_hoppers; }
    bool hopperLocked(ivec3 v) const { return m_lockedHoppers.contains(v); }

    // Pressure plates are known in the loaded world: step() wants bodies.
    bool wantsBodies() const { return !m_plateCells.empty(); }
    usize pendingLogic() const { return m_logic.size(); }

private:
    struct Ctx;
    void set(Ctx& cx, ivec3 v, world::BlockId b, bool wake);
    void processDirty(Ctx& cx, ivec3 v, std::set<ivec3, VoxelLess>& wires, std::set<ivec3, VoxelLess>& users);
    void powerNetwork(Ctx& cx, ivec3 seed, std::unordered_set<ivec3, CircuitVoxelHash>& seen,
                      std::set<ivec3, VoxelLess>& users);
    bool sourceOn(const world::World& world, ivec3 from, ivec3 at) const;
    void evaluateLogic(Ctx& cx, ivec3 v);
    void evaluateUser(Ctx& cx, ivec3 v);
    bool extend(Ctx& cx, ivec3 v, const world::CircuitPart& p);
    void retract(Ctx& cx, ivec3 v, const world::CircuitPart& p);
    bool emptyFor(const world::World& world, world::BlockId b) const;
    bool movable(Ctx& cx, ivec3 v, world::BlockId b) const;
    void scheduleLogic(ivec3 v, net::Tick due);

    const world::BlockRegistry& m_registry;
    world::CircuitTable m_table;
    CircuitParams m_params;
    world::DoorTable m_doors;

    std::set<ivec3, VoxelLess> m_dirty;
    std::map<net::Tick, std::set<ivec3, VoxelLess>> m_logic; // due tick -> logic blocks
    std::map<ivec3, net::Tick, VoxelLess> m_logicDue;        // earliest queued tick per logic block
    std::map<ivec3, net::Tick, VoxelLess> m_buttons;         // pressed buttons -> release tick
    std::map<ivec3, net::Tick, VoxelLess> m_plates;          // pressed plates -> last tick something stood there
    std::map<ivec3, bool, VoxelLess> m_doorPower;            // door bottom half -> powered last time
    std::set<ivec3, VoxelLess> m_hoppers;
    std::set<ivec3, VoxelLess> m_plateCells;
    std::set<ivec3, VoxelLess> m_lockedHoppers;
};

} // namespace dc::sim
