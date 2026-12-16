// Role -> block id per town style. Every entry is a list of block names tried
// in order (so towns pick up new blocks as soon as they are registered) and a
// final fallback that always exists or is "leave as generated".

#include <initializer_list>
#include <string>

#include "palette.hpp"

namespace dc::game::towns {

using world::BlockId;
using world::BlockRegistry;
using world::kInvalidBlock;

namespace {

struct Resolver {
    const BlockRegistry& reg;
    BlockId core(const char* name) const {
        const auto id = reg.find(name);
        return id ? *id : world::kAir;
    }
    BlockId pick(std::initializer_list<const char*> names, BlockId fallback) const {
        for (const char* n : names)
            if (const auto id = reg.find(n))
                return *id;
        return fallback;
    }
};

const char* const kFacingSuffix[4] = {"", "_east", "_south", "_west"};

void setAll(TownPalette& p, Role r, BlockId id) { p.ids[static_cast<usize>(r)].fill(id); }

// <material>_stairs[_east|_south|_west]; falls back to `full` per facing.
void setStairs(TownPalette& p, const Resolver& R, Role r, std::initializer_list<const char*> materials, BlockId full) {
    for (usize f = 0; f < 4; ++f) {
        BlockId id = kInvalidBlock;
        for (const char* m : materials) {
            if (const auto found = R.reg.find(std::string(m) + "_stairs" + kFacingSuffix[f])) {
                id = *found;
                break;
            }
        }
        p.ids[static_cast<usize>(r)][f] = id != kInvalidBlock ? id : full;
    }
}

} // namespace

TownPalette makeTownPalette(const BlockRegistry& reg, TownStyle style) {
    const Resolver R{reg};
    TownPalette p;
    for (auto& row : p.ids)
        row.fill(kInvalidBlock);

    const BlockId stone = R.core("stone"), dirt = R.core("dirt"), grass = R.core("grass");
    const BlockId cobble = R.pick({"cobblestone"}, stone);
    const BlockId oakPlanks = R.pick({"oak_planks"}, dirt);
    const BlockId oakLog = R.pick({"oak_log"}, oakPlanks);

    setAll(p, Role::Air, world::kAir);
    setAll(p, Role::Ground, grass);
    setAll(p, Role::Soil, dirt);
    const BlockId hedge = R.pick({"oak_leaves"}, kInvalidBlock);
    setAll(p, Role::Hedge, hedge);
    setAll(p, Role::Trunk, oakLog);
    setAll(p, Role::Flower, R.pick({"flower_red"}, kInvalidBlock));
    setAll(p, Role::FlowerAlt, R.pick({"flower_gold", "flower_red"}, kInvalidBlock));
    setAll(p, Role::Barrel, R.pick({"barrel"}, oakLog));
    setAll(p, Role::Crate, R.pick({"crate"}, oakPlanks));
    setAll(p, Role::Hay, R.pick({"hay_bale"}, kInvalidBlock));
    setAll(p, Role::Furnace, R.pick({"furnace"}, kInvalidBlock));
    setAll(p, Role::Workbench, R.pick({"workbench"}, kInvalidBlock));
    setAll(p, Role::Campfire, R.pick({"campfire"}, kInvalidBlock));
    setAll(p, Role::Bookshelf, R.pick({"bookshelf"}, kInvalidBlock));
    setAll(p, Role::BrewingStand, R.pick({"brewing_stand"}, kInvalidBlock));
    setAll(p, Role::CartographyTable, R.pick({"cartography_table"}, kInvalidBlock));
    setAll(p, Role::Window, R.pick({"glass"}, world::kAir));
    setAll(p, Role::Bars, R.pick({"iron_bars"}, world::kAir));
    setAll(p, Role::Bell, R.pick({"bell"}, kInvalidBlock));
    setAll(p, Role::Light, R.pick({"lantern", "torch"}, kInvalidBlock));
    setAll(p, Role::DimLight, R.pick({"soul_lantern", "lantern", "torch"}, kInvalidBlock));
    setAll(p, Role::Bone, R.pick({"bone"}, stone));
    setAll(p, Role::GateFrame, R.pick({"obsidian"}, stone));
    setAll(p, Role::GateCore, R.pick({"hellrock"}, stone));
    setAll(p, Role::CryptWall, R.pick({"mossy_stone_bricks", "stone_bricks", "mossy_cobblestone"}, cobble));
    setAll(p, Role::CryptFloor, R.pick({"flagstones", "cracked_stone_bricks", "cobblestone"}, stone));
    for (usize f = 0; f < 4; ++f)
    {
        p.ids[static_cast<usize>(Role::Ladder)][f] = R.pick({(std::string("ladder") + kFacingSuffix[f]).c_str()}, world::kAir);
        // Doors stand open so villagers come and go (an open door is not solid).
        p.ids[static_cast<usize>(Role::Door)][f] =
            R.pick({(std::string("oak_door_open") + kFacingSuffix[f]).c_str()}, world::kAir);
        p.ids[static_cast<usize>(Role::DoorTop)][f] =
            R.pick({(std::string("oak_door_open_top") + kFacingSuffix[f]).c_str()}, world::kAir);
    }
    setStairs(p, R, Role::Stair, {"stone_bricks", "cobblestone", "stone"}, R.pick({"stone_bricks"}, cobble));

    switch (style) {
    case TownStyle::Timber: {
        setAll(p, Role::Foundation, cobble);
        setAll(p, Role::Floor, oakPlanks);
        setAll(p, Role::Wall, R.pick({"plaster"}, oakPlanks));
        setAll(p, Role::WallAlt, R.pick({"timber_frame_cross", "timber_frame"}, oakPlanks));
        setAll(p, Role::Beam, oakLog);
        const BlockId roof = R.pick({"thatch"}, R.pick({"pine_planks"}, oakPlanks));
        setAll(p, Role::Roof, roof);
        setStairs(p, R, Role::RoofStair, {"thatch"}, roof);
        const BlockId shingles = R.pick({"wood_shingles"}, roof);
        setAll(p, Role::RoofAlt, shingles);
        setStairs(p, R, Role::RoofAltStair, {"wood_shingles"}, shingles);
        setAll(p, Role::Gable, R.pick({"timber_frame", "plaster"}, oakPlanks));
        setAll(p, Role::Road, R.pick({"dirt_path"}, R.pick({"gravel"}, dirt)));
        setAll(p, Role::Plaza, R.pick({"cobbled_road", "flagstones"}, cobble));
        setAll(p, Role::Post, R.pick({"oak_fence"}, oakLog));
        setAll(p, Role::Fence, R.pick({"oak_fence"}, hedge));
        setStairs(p, R, Role::Bench, {"oak"}, oakPlanks);
        setAll(p, Role::ClothA, R.pick({"cloth_red"}, oakPlanks));
        setAll(p, Role::ClothB, R.pick({"cloth_white"}, R.pick({"plaster"}, oakPlanks)));
        break;
    }
    case TownStyle::Fortress: {
        const BlockId bricks = R.pick({"stone_bricks"}, cobble);
        const BlockId pine = R.pick({"pine_planks"}, oakPlanks);
        setAll(p, Role::Foundation, R.pick({"cobblestone"}, stone));
        setAll(p, Role::Floor, pine);
        setAll(p, Role::Wall, bricks);
        setAll(p, Role::WallAlt, R.pick({"sandstone", "stone_bricks"}, cobble));
        setAll(p, Role::Beam, R.pick({"pine_log"}, oakLog));
        const BlockId roof = R.pick({"clay_tiles"}, R.pick({"wood_shingles"}, pine));
        setAll(p, Role::Roof, roof);
        setStairs(p, R, Role::RoofStair, {"clay_tiles"}, roof);
        p.ids[static_cast<usize>(Role::RoofAlt)] = p.ids[static_cast<usize>(Role::Roof)];
        p.ids[static_cast<usize>(Role::RoofAltStair)] = p.ids[static_cast<usize>(Role::RoofStair)];
        setAll(p, Role::Gable, bricks);
        setAll(p, Role::Road, R.pick({"cobbled_road"}, cobble));
        setAll(p, Role::Plaza, R.pick({"flagstones", "cobbled_road"}, cobble));
        setAll(p, Role::Post, R.pick({"pine_fence", "oak_fence"}, R.pick({"pine_log"}, oakLog)));
        setAll(p, Role::Fence, R.pick({"pine_fence", "oak_fence"}, hedge));
        setStairs(p, R, Role::Bench, {"pine", "oak"}, pine);
        setAll(p, Role::ClothA, R.pick({"cloth_blue"}, pine));
        setAll(p, Role::ClothB, R.pick({"cloth_white"}, bricks));
        break;
    }
    case TownStyle::Blackwood: {
        const BlockId planks = R.pick({"blackwood_planks", "stained_planks"}, R.pick({"pine_planks"}, oakPlanks));
        setAll(p, Role::Foundation, R.pick({"mossy_cobblestone"}, cobble));
        setAll(p, Role::Floor, planks);
        setAll(p, Role::Wall, planks);
        setAll(p, Role::WallAlt, R.pick({"stained_planks", "blackwood_planks"}, planks));
        setAll(p, Role::Beam, R.pick({"blackwood_log"}, R.pick({"pine_log"}, oakLog)));
        const BlockId roof = R.pick({"slate_tiles"}, cobble);
        setAll(p, Role::Roof, roof);
        setStairs(p, R, Role::RoofStair, {"slate_tiles"}, roof);
        p.ids[static_cast<usize>(Role::RoofAlt)] = p.ids[static_cast<usize>(Role::Roof)];
        p.ids[static_cast<usize>(Role::RoofAltStair)] = p.ids[static_cast<usize>(Role::RoofStair)];
        setAll(p, Role::Gable, planks);
        setAll(p, Role::Road, R.pick({"gravel"}, dirt));
        setAll(p, Role::Plaza, R.pick({"mossy_cobblestone", "cobbled_road"}, cobble));
        setAll(p, Role::Post, R.pick({"blackwood_fence", "pine_fence"}, R.pick({"blackwood_log"}, oakLog)));
        setAll(p, Role::Fence, R.pick({"blackwood_fence", "pine_fence"}, kInvalidBlock));
        setAll(p, Role::Light, R.pick({"soul_lantern", "lantern", "torch"}, kInvalidBlock));
        setStairs(p, R, Role::Bench, {"blackwood", "pine"}, planks);
        setAll(p, Role::ClothA, R.pick({"cloth_white"}, planks));
        setAll(p, Role::ClothB, planks);
        setAll(p, Role::Trunk, R.pick({"blackwood_log"}, R.pick({"pine_log"}, oakLog)));
        setAll(p, Role::Hedge, kInvalidBlock); // bare, dead trees
        setAll(p, Role::Flower, kInvalidBlock); // no flowers in the gloomy hamlets
        setAll(p, Role::FlowerAlt, kInvalidBlock);
        break;
    }
    case TownStyle::Desert: {
        const BlockId sandstone = R.pick({"sandstone"}, R.core("sand"));
        const BlockId planks = R.pick({"acacia_planks", "jungle_planks"}, oakPlanks);
        const BlockId sand = R.pick({"sand"}, dirt);
        setAll(p, Role::Ground, sand);
        setAll(p, Role::Soil, sand);
        setAll(p, Role::Foundation, sandstone);
        setAll(p, Role::Floor, planks);
        setAll(p, Role::Wall, sandstone);
        setAll(p, Role::WallAlt, R.pick({"red_sandstone", "orange_terracotta", "terracotta"}, sandstone));
        setAll(p, Role::Beam, R.pick({"acacia_log"}, oakLog));
        const BlockId roof = R.pick({"clay_tiles", "terracotta"}, planks);
        setAll(p, Role::Roof, roof);
        setStairs(p, R, Role::RoofStair, {"clay_tiles"}, roof);
        setAll(p, Role::Gable, sandstone);
        setAll(p, Role::Road, R.pick({"red_sand", "gravel"}, sandstone));
        setAll(p, Role::Plaza, R.pick({"flagstones", "cobbled_road"}, sandstone));
        setAll(p, Role::Post, R.pick({"acacia_fence", "oak_fence"}, R.pick({"acacia_log"}, oakLog)));
        setAll(p, Role::Fence, R.pick({"acacia_fence", "oak_fence"}, kInvalidBlock));
        setStairs(p, R, Role::Bench, {"acacia", "oak"}, planks);
        setAll(p, Role::ClothA, R.pick({"cloth_red"}, planks));
        setAll(p, Role::ClothB, R.pick({"cloth_white"}, sandstone));
        setAll(p, Role::Trunk, R.pick({"acacia_log"}, oakLog));
        setAll(p, Role::Hedge, R.pick({"acacia_leaves"}, kInvalidBlock));
        setAll(p, Role::Flower, R.pick({"dead_bush"}, kInvalidBlock));
        setAll(p, Role::FlowerAlt, R.pick({"dry_grass"}, kInvalidBlock));
        break;
    }
    case TownStyle::Alpine: {
        const BlockId pinePlanks = R.pick({"pine_planks"}, oakPlanks);
        const BlockId pineLog = R.pick({"pine_log"}, oakLog);
        setAll(p, Role::Ground, R.pick({"snowy_grass"}, grass));
        setAll(p, Role::Foundation, cobble);
        setAll(p, Role::Floor, pinePlanks);
        setAll(p, Role::Wall, pineLog);
        setAll(p, Role::WallAlt, pinePlanks);
        setAll(p, Role::Beam, pineLog);
        const BlockId roof = R.pick({"wood_shingles"}, pinePlanks);
        setAll(p, Role::Roof, roof);
        setStairs(p, R, Role::RoofStair, {"wood_shingles", "pine"}, roof);
        setAll(p, Role::Gable, pinePlanks);
        setAll(p, Role::Road, R.pick({"gravel"}, dirt));
        setAll(p, Role::Plaza, R.pick({"cobbled_road", "flagstones"}, cobble));
        setAll(p, Role::Post, R.pick({"pine_fence", "oak_fence"}, pineLog));
        setAll(p, Role::Fence, R.pick({"pine_fence", "oak_fence"}, kInvalidBlock));
        setStairs(p, R, Role::Bench, {"pine", "oak"}, pinePlanks);
        setAll(p, Role::ClothA, R.pick({"cloth_red"}, pinePlanks));
        setAll(p, Role::ClothB, R.pick({"cloth_white"}, pinePlanks));
        setAll(p, Role::Trunk, pineLog);
        setAll(p, Role::Hedge, R.pick({"pine_needles"}, kInvalidBlock));
        setAll(p, Role::Flower, kInvalidBlock);
        setAll(p, Role::FlowerAlt, kInvalidBlock);
        break;
    }
    }
    return p;
}

} // namespace dc::game::towns
