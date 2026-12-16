#include "dc/world/doors.hpp"

#include <string>

namespace dc::world {

namespace {

constexpr const char* kSuffix[kFacingCount] = {"", "_east", "_south", "_west"};
constexpr u32 kIds = 16; // facing + 4 * top + 8 * open

// Where the open panel hangs: a quarter turn from the closed one.
Facing openFacing(Facing closed) { return static_cast<Facing>((static_cast<u32>(closed) + 1) % kFacingCount); }

} // namespace

BlockId addDoorFamily(BlockRegistry& registry, std::string_view name, std::string_view bottomTexture,
                      std::string_view topTexture, f32 hardness) {
    const std::string base(name);
    if (registry.find(base))
        return kInvalidBlock;
    BlockId family = kInvalidBlock;
    // Every part is in the one family, so each breaks into (and is held as) the door item.
    for (u32 open = 0; open < 2; ++open)
        for (u32 top = 0; top < 2; ++top)
            for (u32 f = 0; f < kFacingCount; ++f) {
                const Facing closed = static_cast<Facing>(f);
                BlockDesc d = BlockDesc::uniform(base + (open ? "_open" : "") + (top ? "_top" : "") + kSuffix[f],
                                                 std::string(top ? topTexture : bottomTexture));
                d.shape = BlockShape::Ladder;
                d.facing = open ? openFacing(closed) : closed;
                d.top = top != 0;
                d.solid = open == 0;
                d.opaque = false;
                d.cutout = true;
                d.climbable = false;
                d.hardness = hardness;
                if (family != kInvalidBlock)
                    d.family = base;
                const BlockId id = registry.add(d);
                if (id == kInvalidBlock)
                    return kInvalidBlock;
                if (family == kInvalidBlock)
                    family = id;
            }
    return family;
}

DoorTable::DoorTable(const BlockRegistry& registry) {
    for (usize i = 1; i + kIds <= registry.size(); ++i) {
        const BlockId id = static_cast<BlockId>(i);
        const BlockInfo& info = registry.info(id);
        if (info.shape != BlockShape::Ladder || info.family != id || info.climbable || !info.name.ends_with("_door"))
            continue;
        const BlockInfo& last = registry.info(static_cast<BlockId>(id + kIds - 1));
        if (last.family == id && last.name == info.name + "_open_top_west") {
            m_kinds.push_back(id);
            i += kIds - 1;
        }
    }
}

std::optional<DoorPart> DoorTable::part(BlockId id) const {
    for (BlockId k : m_kinds)
        if (id >= k && id < k + kIds) {
            const u32 off = static_cast<u32>(id - k);
            return DoorPart{k, static_cast<Facing>(off % kFacingCount), (off / 4) % 2 != 0, off / 8 != 0};
        }
    return std::nullopt;
}

BlockId DoorTable::variant(BlockId door, Facing closedFacing, bool top, bool open) const {
    for (BlockId k : m_kinds)
        if (k == door)
            return static_cast<BlockId>(k + static_cast<u32>(closedFacing) + (top ? 4u : 0u) + (open ? 8u : 0u));
    return kInvalidBlock;
}

BlockId DoorTable::toggled(BlockId id) const {
    const std::optional<DoorPart> p = part(id);
    return p ? variant(p->door, p->facing, p->top, !p->open) : kInvalidBlock;
}

BlockId DoorTable::partner(BlockId id) const {
    const std::optional<DoorPart> p = part(id);
    return p ? variant(p->door, p->facing, !p->top, p->open) : kInvalidBlock;
}

i32 DoorTable::partnerDy(BlockId id) const {
    const std::optional<DoorPart> p = part(id);
    return !p ? 0 : p->top ? -1 : 1;
}

} // namespace dc::world
