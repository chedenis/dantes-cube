// Circuit blocks: registration, lookup and the small rules shared by the sim,
// the mesher and the client (docs/circuits.md).

#include "dc/world/circuits.hpp"

#include <string>

#include "dc/world/doors.hpp"
#include "dc/world/shapes.hpp"

namespace dc::world {

namespace {

constexpr const char* kFacingSuffix[kFacingCount] = {"", "_east", "_south", "_west"};
constexpr const char* kFacingLetter[kFacingCount] = {"n", "e", "s", "w"};
constexpr const char* kOpName[kLogicOpCount] = {"and", "or", "not"};

// Six directions as (facing, pitch): up, down, then the four facings.
struct Dir6 {
    Facing facing;
    i8 pitch;
    const char* suffix;
};
constexpr Dir6 kDirs[6] = {{Facing::North, 1, "_up"},     {Facing::North, -1, "_down"},
                           {Facing::North, 0, "_north"},  {Facing::East, 0, "_east"},
                           {Facing::South, 0, "_south"},  {Facing::West, 0, "_west"}};

u8 faceIndex(ivec3 d) {
    if (d.x > 0) return static_cast<u8>(Face::PosX);
    if (d.x < 0) return static_cast<u8>(Face::NegX);
    if (d.y > 0) return static_cast<u8>(Face::PosY);
    if (d.y < 0) return static_cast<u8>(Face::NegY);
    if (d.z > 0) return static_cast<u8>(Face::PosZ);
    return static_cast<u8>(Face::NegZ);
}

BlockDesc shapedDesc(std::string name, const std::string& texture, BlockShape shape) {
    BlockDesc d = BlockDesc::uniform(std::move(name), texture);
    d.shape = shape;
    d.opaque = false;
    return d;
}

} // namespace

ivec3 facingOffset(Facing f) {
    switch (f) {
    case Facing::North: return {0, 0, -1};
    case Facing::East: return {1, 0, 0};
    case Facing::South: return {0, 0, 1};
    case Facing::West: return {-1, 0, 0};
    }
    return {0, 0, -1};
}

ivec3 pointOffset(Facing f, i8 pitch) {
    if (pitch > 0)
        return {0, 1, 0};
    if (pitch < 0)
        return {0, -1, 0};
    return facingOffset(f);
}

Facing turnRight(Facing f) { return static_cast<Facing>((static_cast<u32>(f) + 1) % kFacingCount); }
Facing turnLeft(Facing f) { return static_cast<Facing>((static_cast<u32>(f) + 3) % kFacingCount); }
Facing oppositeFacing(Facing f) { return static_cast<Facing>((static_cast<u32>(f) + 2) % kFacingCount); }

u32 logicInputSides(LogicOp op, Facing facing, std::array<ivec3, 3>& out) {
    out[0] = facingOffset(oppositeFacing(facing));
    if (op == LogicOp::Not)
        return 1;
    out[1] = facingOffset(turnLeft(facing));
    out[2] = facingOffset(turnRight(facing));
    return 3;
}

bool logicOutput(LogicOp op, u32 connected, u32 on) {
    switch (op) {
    case LogicOp::And: return connected > 0 && on == connected;
    case LogicOp::Or: return on > 0;
    case LogicOp::Not: return on == 0;
    }
    return false;
}

LogicOp nextLogicOp(LogicOp op) { return static_cast<LogicOp>((static_cast<u32>(op) + 1) % kLogicOpCount); }

bool wireJoins(const CircuitTable& table, BlockId neighbor, ivec3 offset) {
    const CircuitPart& p = table.part(neighbor);
    if (p.kind == CircuitKind::Wire)
        return true;
    if (offset.y != 0 || p.kind == CircuitKind::None || p.kind == CircuitKind::PistonHead)
        return false;
    if (p.kind == CircuitKind::Logic) {
        // offset points from the wire to the logic block; the block's side facing
        // the wire is -offset.
        const ivec3 side = -offset;
        if (side == facingOffset(p.facing))
            return true;
        std::array<ivec3, 3> in{};
        const u32 n = logicInputSides(p.op, p.facing, in);
        for (u32 i = 0; i < n; ++i)
            if (in[i] == side)
                return true;
        return false;
    }
    return true;
}

BlockId circuitPlacement(const CircuitTable& table, BlockId block, f32 yaw, f32 pitch, ivec3 hitNormal) {
    CircuitPart p = table.part(block);
    const Facing look = facingFromYaw(yaw);
    switch (p.kind) {
    case CircuitKind::Lever:
    case CircuitKind::Logic:
        p.facing = look;
        p.on = false;
        if (p.kind == CircuitKind::Logic)
            p.op = LogicOp::And;
        break;
    case CircuitKind::Piston: {
        constexpr f32 kSteep = 0.87f; // about 50 degrees
        p.on = false;
        p.pitch = pitch < -kSteep ? i8{1} : pitch > kSteep ? i8{-1} : i8{0};
        p.facing = p.pitch != 0 ? Facing::North : oppositeFacing(look);
        break;
    }
    case CircuitKind::Hopper:
        if (hitNormal.y != 0 || hitNormal == ivec3(0)) {
            p.pitch = -1;
            p.facing = Facing::North;
        } else {
            p.pitch = 0;
            // the spout points back into the clicked block: against the normal
            p.facing = hitNormal.x > 0 ? Facing::West : hitNormal.x < 0 ? Facing::East
                     : hitNormal.z > 0 ? Facing::North : Facing::South;
        }
        break;
    default: return block;
    }
    const BlockId id = table.find(p);
    return id == kInvalidBlock ? block : id;
}

CircuitBlocks addCircuitBlocks(BlockRegistry& r) {
    CircuitBlocks out;
    bool ok = true;
    auto add = [&](const BlockDesc& d) {
        const BlockId id = r.add(d);
        ok &= id != kInvalidBlock;
        return id;
    };

    // Wire: brimstone dust laid on a block.
    {
        BlockDesc d = shapedDesc("wire", "wire", BlockShape::Wire);
        d.solid = false;
        d.hardness = 0.0f;
        out.wire = add(d);
        d = shapedDesc("wire_on", "wire_on", BlockShape::Wire);
        d.solid = false;
        d.hardness = 0.0f;
        d.family = "wire";
        add(d);
    }
    // Lever: four facings (which way it throws), off then on.
    for (u32 on = 0; on < 2; ++on)
        for (u32 f = 0; f < kFacingCount; ++f) {
            BlockDesc d = shapedDesc(std::string("lever") + (on ? "_on" : "") + kFacingSuffix[f],
                                     on ? "lever_on" : "lever", BlockShape::Lever);
            d.solid = false;
            d.hardness = 0.75f; // Minecraft 0.5 x 1.5
            d.faceTextures[static_cast<u8>(Face::PosY)] = on ? "lever_on_top" : "lever_top";
            d.facing = static_cast<Facing>(f);
            d.top = on != 0;
            if (on || f)
                d.family = "lever";
            const BlockId id = add(d);
            if (!on && !f)
                out.lever = id;
        }
    for (u32 on = 0; on < 2; ++on) {
        BlockDesc d = shapedDesc(on ? "button_on" : "button", on ? "button_on" : "button", BlockShape::Button);
        d.solid = false;
        d.hardness = 0.75f;
        d.top = on != 0;
        if (on)
            d.family = "button";
        const BlockId id = add(d);
        if (!on)
            out.button = id;
    }
    for (u32 on = 0; on < 2; ++on) {
        BlockDesc d = shapedDesc(on ? "pressure_plate_on" : "pressure_plate",
                                 on ? "pressure_plate_on" : "pressure_plate", BlockShape::Plate);
        d.solid = false;
        d.hardness = 0.75f;
        d.top = on != 0;
        if (on)
            d.family = "pressure_plate";
        const BlockId id = add(d);
        if (!on)
            out.pressurePlate = id;
    }
    {
        BlockDesc d = BlockDesc::uniform("power_block", "power_block");
        d.hardness = 7.5f; // Minecraft 5 x 1.5
        d.lightEmission = 4;
        out.powerBlock = add(d);
    }
    // Logic block: op x on x facing. The first id (AND, off, North) is the item.
    for (u32 op = 0; op < kLogicOpCount; ++op)
        for (u32 on = 0; on < 2; ++on)
            for (u32 f = 0; f < kFacingCount; ++f) {
                const bool first = op == 0 && on == 0 && f == 0;
                const std::string look = std::string("logic_") + kOpName[op] + (on ? "_on" : "");
                const std::string name =
                    first ? std::string("logic_block")
                          : std::string("logic_block_") + kOpName[op] + (on ? "_on" : "") + kFacingSuffix[f];
                BlockDesc d = shapedDesc(name, look + "_side",
                                         op == 0 ? BlockShape::LogicAnd
                                                 : op == 1 ? BlockShape::LogicOr : BlockShape::LogicNot);
                d.faceTextures[static_cast<u8>(Face::PosY)] = look + "_top_" + kFacingLetter[f];
                d.faceTextures[static_cast<u8>(Face::NegY)] = "logic_bottom";
                d.hardness = 0.75f;
                d.facing = static_cast<Facing>(f);
                if (!first)
                    d.family = "logic_block";
                const BlockId id = add(d);
                if (first)
                    out.logic = id;
            }
    for (u32 on = 0; on < 2; ++on) {
        BlockDesc d = BlockDesc::uniform(on ? "lamp_on" : "lamp", on ? "lamp_on" : "lamp");
        d.hardness = 0.45f; // Minecraft 0.3 x 1.5
        d.lightEmission = on ? 15 : 0;
        if (on)
            d.family = "lamp";
        const BlockId id = add(d);
        if (!on)
            out.lamp = id;
    }
    // Pistons: retracted cubes in six directions, then extended bases.
    for (u32 sticky = 0; sticky < 2; ++sticky) {
        const std::string base = sticky ? "sticky_piston" : "piston";
        for (u32 ext = 0; ext < 2; ++ext)
            for (u32 k = 0; k < 6; ++k) {
                const Dir6& dir = kDirs[k];
                const bool first = ext == 0 && k == 0;
                BlockDesc d = BlockDesc::uniform(first ? base : base + (ext ? "_extended" : "") + dir.suffix,
                                                 "piston_side");
                const ivec3 front = pointOffset(dir.facing, dir.pitch);
                d.faceTextures[faceIndex(front)] = ext ? "piston_inner" : base + "_front";
                d.faceTextures[faceIndex(-front)] = "piston_back";
                d.hardness = 0.75f;
                d.facing = dir.facing;
                d.pitch = dir.pitch;
                if (ext) {
                    d.shape = BlockShape::PistonBase;
                    d.opaque = false;
                }
                if (!first)
                    d.family = base;
                const BlockId id = add(d);
                if (first)
                    (sticky ? out.stickyPiston : out.piston) = id;
            }
    }
    for (u32 sticky = 0; sticky < 2; ++sticky) {
        const std::string base = sticky ? "sticky_piston_head" : "piston_head";
        for (u32 k = 0; k < 6; ++k) {
            const Dir6& dir = kDirs[k];
            BlockDesc d = shapedDesc(k == 0 ? base : base + dir.suffix, "piston_head_side", BlockShape::PistonHead);
            const ivec3 front = pointOffset(dir.facing, dir.pitch);
            d.faceTextures[faceIndex(front)] = sticky ? "sticky_piston_front" : "piston_front";
            d.faceTextures[faceIndex(-front)] = "piston_head_back";
            d.hardness = 0.75f;
            d.facing = dir.facing;
            d.pitch = dir.pitch;
            if (k)
                d.family = base;
            const BlockId id = add(d);
            if (k == 0)
                (sticky ? out.stickyPistonHead : out.pistonHead) = id;
        }
    }
    // Hoppers: spout down (the item), then the four sides.
    for (u32 k = 0; k < 5; ++k) {
        static constexpr const char* kSuffix[5] = {"", "_north", "_east", "_south", "_west"};
        BlockDesc d = shapedDesc(std::string("hopper") + kSuffix[k], "hopper_side", BlockShape::Hopper);
        d.faceTextures[static_cast<u8>(Face::PosY)] = "hopper_top";
        d.faceTextures[static_cast<u8>(Face::NegY)] = "hopper_bottom";
        d.hardness = 4.5f; // Minecraft 3 x 1.5
        d.pitch = k == 0 ? i8{-1} : i8{0};
        d.facing = k == 0 ? Facing::North : static_cast<Facing>(k - 1);
        if (k)
            d.family = "hopper";
        const BlockId id = add(d);
        if (k == 0)
            out.hopper = id;
    }
    if (!ok)
        return CircuitBlocks{};
    return out;
}

CircuitTable::CircuitTable(const BlockRegistry& r) {
    auto id = [&](const std::string& name) { return r.find(name).value_or(kInvalidBlock); };
    m_blocks.wire = id("wire");
    m_blocks.lever = id("lever");
    m_blocks.button = id("button");
    m_blocks.pressurePlate = id("pressure_plate");
    m_blocks.powerBlock = id("power_block");
    m_blocks.logic = id("logic_block");
    m_blocks.lamp = id("lamp");
    m_blocks.piston = id("piston");
    m_blocks.stickyPiston = id("sticky_piston");
    m_blocks.pistonHead = id("piston_head");
    m_blocks.stickyPistonHead = id("sticky_piston_head");
    m_blocks.hopper = id("hopper");
    m_parts.assign(r.size(), CircuitPart{});
    if (m_blocks.wire == kInvalidBlock)
        return;
    auto setRun = [&](BlockId first, u32 count, auto&& fill) {
        if (first == kInvalidBlock || first + count > r.size())
            return;
        for (u32 i = 0; i < count; ++i) {
            CircuitPart& p = m_parts[first + i];
            const BlockInfo& info = r.info(static_cast<BlockId>(first + i));
            p.family = first;
            p.facing = info.facing;
            p.pitch = info.pitch;
            fill(p, i);
        }
    };
    setRun(m_blocks.wire, 2, [](CircuitPart& p, u32 i) { p.kind = CircuitKind::Wire, p.on = i == 1; });
    setRun(m_blocks.lever, 8, [](CircuitPart& p, u32 i) { p.kind = CircuitKind::Lever, p.on = i >= 4; });
    setRun(m_blocks.button, 2, [](CircuitPart& p, u32 i) { p.kind = CircuitKind::Button, p.on = i == 1; });
    setRun(m_blocks.pressurePlate, 2,
           [](CircuitPart& p, u32 i) { p.kind = CircuitKind::PressurePlate, p.on = i == 1; });
    setRun(m_blocks.powerBlock, 1, [](CircuitPart& p, u32) { p.kind = CircuitKind::PowerBlock, p.on = true; });
    setRun(m_blocks.logic, kLogicOpCount * 8, [](CircuitPart& p, u32 i) {
        p.kind = CircuitKind::Logic;
        p.op = static_cast<LogicOp>(i / 8);
        p.on = (i / 4) % 2 == 1;
    });
    setRun(m_blocks.lamp, 2, [](CircuitPart& p, u32 i) { p.kind = CircuitKind::Lamp, p.on = i == 1; });
    setRun(m_blocks.piston, 12, [](CircuitPart& p, u32 i) { p.kind = CircuitKind::Piston, p.on = i >= 6; });
    setRun(m_blocks.stickyPiston, 12, [](CircuitPart& p, u32 i) {
        p.kind = CircuitKind::Piston, p.on = i >= 6, p.sticky = true;
    });
    setRun(m_blocks.pistonHead, 6, [](CircuitPart& p, u32) { p.kind = CircuitKind::PistonHead; });
    setRun(m_blocks.stickyPistonHead, 6, [](CircuitPart& p, u32) { p.kind = CircuitKind::PistonHead, p.sticky = true; });
    setRun(m_blocks.hopper, 5, [](CircuitPart& p, u32) { p.kind = CircuitKind::Hopper; });
    const DoorTable doors(r);
    for (BlockId k : doors.kinds())
        for (u32 i = 0; i < 16 && k + i < r.size(); ++i) {
            CircuitPart& p = m_parts[k + i];
            p.kind = CircuitKind::Door;
            p.family = k;
            p.on = i >= 8;
        }
}

BlockId CircuitTable::find(const CircuitPart& want) const {
    for (usize i = 0; i < m_parts.size(); ++i) {
        const CircuitPart& p = m_parts[i];
        if (p.kind != want.kind || p.kind == CircuitKind::Door || p.kind == CircuitKind::None)
            continue;
        if (p.on != want.on || p.sticky != want.sticky || p.op != want.op)
            continue;
        const bool sixWay = p.kind == CircuitKind::Piston || p.kind == CircuitKind::PistonHead ||
                            p.kind == CircuitKind::Hopper;
        if (sixWay && p.pitch != want.pitch)
            continue;
        if ((sixWay && p.pitch != 0) || p.kind == CircuitKind::Wire || p.kind == CircuitKind::Button ||
            p.kind == CircuitKind::PressurePlate || p.kind == CircuitKind::PowerBlock || p.kind == CircuitKind::Lamp ||
            p.facing == want.facing)
            return static_cast<BlockId>(i);
    }
    return kInvalidBlock;
}

BlockId CircuitTable::withOn(BlockId id, bool on) const {
    CircuitPart p = part(id);
    if (p.kind == CircuitKind::None || p.kind == CircuitKind::PowerBlock || p.kind == CircuitKind::Door ||
        p.kind == CircuitKind::PistonHead || p.kind == CircuitKind::Hopper || p.on == on)
        return id;
    p.on = on;
    const BlockId found = find(p);
    return found == kInvalidBlock ? id : found;
}

} // namespace dc::world
