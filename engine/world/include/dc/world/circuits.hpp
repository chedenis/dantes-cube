#pragma once
// Circuits (frozen interface; docs/circuits.md): wires, switches, the logic
// block, lamps, pistons and hoppers. Power is plain on/off. There is no signal
// strength, no distance limit and no hidden rule about which way a wire
// "points": a wire carries power to everything it visibly touches.
//
// Blocks (registered in one run by addCircuitBlocks, ids never move):
//
//   wire, wire_on                      wire lying on top of a block (shape Wire)
//   lever[_on][_east|_south|_west]     floor lever (shape Lever, `top` = on)
//   button, button_on                  floor button, on for buttonTicks after a press
//   pressure_plate, pressure_plate_on  on while a player, creature or item is on it
//   power_block                        always on (a cube)
//   logic_block...                     ONE item, three modes: AND / OR / NOT. Each
//                                      mode is its own shape (LogicAnd/Or/Not) so
//                                      the block's look says what it does. Using it
//                                      (right-click) cycles the mode. Ids:
//                                      logic_block (AND, North, off), then
//                                      logic_block_<and|or|not>[_on][_<facing>]
//   lamp, lamp_on                      lit while powered (light 15)
//   piston..., sticky_piston...        six directions, retracted (cube) and extended
//                                      (shape PistonBase); heads piston_head... and
//                                      sticky_piston_head... (shape PistonHead)
//   hopper[_north|_east|_south|_west]  funnel (shape Hopper), spout down or sideways
//
// Rules:
//   * Sources: a lever that is on, a pressed button or plate, a power block,
//     and a logic block's output (its front side) while the block is on.
//   * A wire network is wires joined to each other (side by side, or one step
//     up or down). It is on when any of its wires touches a source: a source
//     beside it, the block it lies on, or a logic block whose output points at it.
//   * Things that use power (lamps, doors, pistons, hoppers) are powered when a
//     source touches any side of them, a logic output points at them, or an on
//     wire lies beside them or on top of them.
//   * Logic block: output on the `facing` side. AND and OR read the back, left
//     and right sides; NOT reads only the back. An input side counts as
//     connected when a wire, a source or a logic output is there. AND = every
//     connected input on (at least one connected); OR = any input on; NOT = the
//     back input off. A logic block takes logicDelayTicks to react, so loops
//     (a NOT feeding itself) blink instead of locking up.
//   * Pistons push up to kPistonPushLimit blocks; sticky pistons pull one back.
//     Hoppers stop moving items while powered.

#include <array>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/coords.hpp"

namespace dc::world {

enum class CircuitKind : u8 {
    None = 0,
    Wire,
    Lever,
    Button,
    PressurePlate,
    PowerBlock,
    Logic,
    Lamp,
    Piston,     // base, retracted or extended (`on`)
    PistonHead,
    Hopper,
    Door,       // any door (dc/world/doors.hpp): opens while powered
};

enum class LogicOp : u8 { And = 0, Or, Not };
inline constexpr u32 kLogicOpCount = 3;

// Wires, levers, buttons and pressure plates lie on top of a solid block;
// placing one needs that block and breaking it breaks them.
inline bool circuitNeedsFloor(CircuitKind k) {
    return k == CircuitKind::Wire || k == CircuitKind::Lever || k == CircuitKind::Button ||
           k == CircuitKind::PressurePlate;
}

inline constexpr u32 kPistonPushLimit = 12;
inline constexpr u32 kHopperSlots = 5;

struct CircuitPart {
    CircuitKind kind = CircuitKind::None;
    BlockId family = kInvalidBlock; // the item block (wire, lever, logic_block, piston, ...)
    // Wire: carries power. Lever: thrown. Button / plate: pressed. Logic: output
    // on. Lamp: lit. Piston: extended. Power block: always true.
    bool on = false;
    Facing facing = Facing::North; // lever throw, logic output side, piston / head / hopper direction
    i8 pitch = 0;                  // piston / head / hopper: +1 up, -1 down, 0 along `facing`
    LogicOp op = LogicOp::And;
    bool sticky = false;           // sticky piston and its head
};

// Family ids of every circuit block (kInvalidBlock where missing).
struct CircuitBlocks {
    BlockId wire = kInvalidBlock;
    BlockId lever = kInvalidBlock;
    BlockId button = kInvalidBlock;
    BlockId pressurePlate = kInvalidBlock;
    BlockId powerBlock = kInvalidBlock;
    BlockId logic = kInvalidBlock;
    BlockId lamp = kInvalidBlock;
    BlockId piston = kInvalidBlock;
    BlockId stickyPiston = kInvalidBlock;
    BlockId pistonHead = kInvalidBlock;
    BlockId stickyPistonHead = kInvalidBlock;
    BlockId hopper = kInvalidBlock;
};

// Registers every circuit block (see the list above) with its textures
// (docs/circuits.md names them). Returns the family ids; all invalid if any
// name is taken.
CircuitBlocks addCircuitBlocks(BlockRegistry& registry);

// Every circuit block in a registry, found by name, plus doors.
class CircuitTable {
public:
    CircuitTable() = default;
    explicit CircuitTable(const BlockRegistry& registry);

    bool valid() const { return m_blocks.wire != kInvalidBlock; }
    const CircuitBlocks& blocks() const { return m_blocks; }

    const CircuitPart& part(BlockId id) const {
        static const CircuitPart kNone{};
        return id < m_parts.size() ? m_parts[id] : kNone;
    }
    CircuitKind kind(BlockId id) const { return part(id).kind; }
    bool isCircuit(BlockId id) const { return kind(id) != CircuitKind::None; }

    // The id of a part (kind, on, facing, pitch, op, sticky; family ignored),
    // or kInvalidBlock if no block has it. Doors are not looked up here.
    BlockId find(const CircuitPart& part) const;
    // The same block switched on or off (itself if it has no such state).
    BlockId withOn(BlockId id, bool on) const;

private:
    CircuitBlocks m_blocks;
    std::vector<CircuitPart> m_parts; // per BlockId
};

// Unit offset a horizontal facing points to, and a six-way direction
// (pitch +1 up, -1 down, else the facing).
ivec3 facingOffset(Facing f);
ivec3 pointOffset(Facing f, i8 pitch);
Facing turnRight(Facing f); // clockwise seen from above
Facing turnLeft(Facing f);
Facing oppositeFacing(Facing f);

// Logic block inputs: the sides it reads, as offsets from the block (back,
// left, right for AND and OR; back only for NOT). Returns how many were written.
u32 logicInputSides(LogicOp op, Facing facing, std::array<ivec3, 3>& out);
// The output, given how many input sides are connected and how many of those are on.
bool logicOutput(LogicOp op, u32 connected, u32 on);
LogicOp nextLogicOp(LogicOp op);

// The id to place when a player holding a circuit block (its family id)
// clicks a face with normal `hitNormal` looking along yaw / pitch (radians,
// pitch > 0 looks up). Levers throw and logic blocks send their output away
// from the player; pistons face the player (up or down when the player looks
// steeply down or up); a hopper's spout points into the clicked block, or
// down when it was put on top of one. Anything else returns `block`.
BlockId circuitPlacement(const CircuitTable& table, BlockId block, f32 yaw, f32 pitch, ivec3 hitNormal);

// Whether a wire at w joins `neighbor`, the block at w + offset (offset one
// step sideways, possibly one up or down): wires join wires at any of those,
// and everything else that takes part in circuits only side by side at the
// same height (logic blocks only on their input and output sides).
bool wireJoins(const CircuitTable& table, BlockId neighbor, ivec3 offset);

// Link bits (FenceLink | WireLink, dc/world/shapes.hpp) of a wire from its
// neighbourhood: at(dx, dy, dz) gives the block at that offset.
template <class At> u8 wireLinks(const CircuitTable& table, At&& at) {
    struct Side {
        i32 dx, dz;
        u8 flat, up;
    };
    static constexpr Side kSides[4] = {{1, 0, 1, 16}, {-1, 0, 2, 32}, {0, 1, 4, 64}, {0, -1, 8, 128}};
    u8 links = 0;
    for (const Side& s : kSides) {
        if (wireJoins(table, at(s.dx, 0, s.dz), ivec3(s.dx, 0, s.dz)) ||
            wireJoins(table, at(s.dx, -1, s.dz), ivec3(s.dx, -1, s.dz)))
            links |= s.flat;
        if (wireJoins(table, at(s.dx, 1, s.dz), ivec3(s.dx, 1, s.dz)))
            links |= static_cast<u8>(s.flat | s.up);
    }
    return links;
}

} // namespace dc::world
