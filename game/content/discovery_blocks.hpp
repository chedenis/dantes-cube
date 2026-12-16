#pragma once
// Blocks of the discoverable areas (docs/discoveries.md): rare, colourful
// places to stumble upon, from the bright surface down to hell. Registered
// after every other block so older block ids (and saves) keep their numbers.
#include "dc/world/block.hpp"

namespace dc::game {

struct DiscoveryBlocks {
    // Candy Meadow (surface)
    world::BlockId candyGrass = world::kInvalidBlock;
    world::BlockId mintGrass = world::kInvalidBlock;
    world::BlockId stripedMushroom = world::kInvalidBlock;   // Cross plant
    world::BlockId candyMushroomBlock = world::kInvalidBlock;
    world::BlockId mushroomStem = world::kInvalidBlock;      // candy and glowshroom stalks
    world::BlockId sugarCrystal = world::kInvalidBlock;      // faint glow
    // Painted Mesa (surface)
    world::BlockId lavenderTerracotta = world::kInvalidBlock;
    world::BlockId turquoiseTerracotta = world::kInvalidBlock;
    // Autumn Hollow (surface)
    world::BlockId autumnRedLeaves = world::kInvalidBlock;
    world::BlockId autumnGoldLeaves = world::kInvalidBlock;
    world::BlockId autumnCopperLeaves = world::kInvalidBlock;
    world::BlockId leafLitter = world::kInvalidBlock;        // Carpet
    // Glass Dunes (surface)
    world::BlockId sunsetSand = world::kInvalidBlock;
    world::BlockId roseGlass = world::kInvalidBlock;
    world::BlockId amberGlass = world::kInvalidBlock;
    world::BlockId violetGlass = world::kInvalidBlock;
    // Rainbow Falls (surface)
    world::BlockId travertine = world::kInvalidBlock;
    world::BlockId travertineAqua = world::kInvalidBlock;
    world::BlockId travertineYellow = world::kInvalidBlock;
    world::BlockId travertineRust = world::kInvalidBlock;
    // Geode Pockets (shallow caves)
    world::BlockId calcite = world::kInvalidBlock;
    world::BlockId amethystBlock = world::kInvalidBlock;
    world::BlockId citrineBlock = world::kInvalidBlock;
    world::BlockId roseQuartzBlock = world::kInvalidBlock;
    world::BlockId amethystCluster = world::kInvalidBlock;   // Cross, faint glow
    world::BlockId citrineCluster = world::kInvalidBlock;
    world::BlockId roseQuartzCluster = world::kInvalidBlock;
    // Glowshroom Grotto (shallow caves)
    world::BlockId glowMycelium = world::kInvalidBlock;
    world::BlockId glowshroomBlue = world::kInvalidBlock;    // Cross, glows
    world::BlockId glowshroomMagenta = world::kInvalidBlock;
    world::BlockId glowshroomCapBlue = world::kInvalidBlock; // giant caps, glow
    world::BlockId glowshroomCapMagenta = world::kInvalidBlock;
    // Crystal Ice Cave (shallow caves)
    world::BlockId packedIce = world::kInvalidBlock;
    world::BlockId bubbleIce = world::kInvalidBlock;
    world::BlockId icicle = world::kInvalidBlock;            // Cross, hangs from ceilings
    // Verdigris Vault (deep caves)
    world::BlockId verdigrisBricks = world::kInvalidBlock;
    world::BlockId cutVerdigris = world::kInvalidBlock;
    world::BlockId verdigrisBlock = world::kInvalidBlock;
    // Ink Garden (deep caves)
    world::BlockId inkstone = world::kInvalidBlock;
    world::BlockId inkVine = world::kInvalidBlock;           // Cross, glows cyan
    world::BlockId inkPool = world::kInvalidBlock;
    // Bone Orchard (deep caves)
    world::BlockId glowMoss = world::kInvalidBlock;          // Carpet, faint violet glow
    // Obsidian Glassworks (hell)
    world::BlockId obsidianGlass = world::kInvalidBlock;
    world::BlockId moltenGlass = world::kInvalidBlock;       // glows; burns bare feet
    // Sulfur Flats (hell)
    world::BlockId sulfurCrust = world::kInvalidBlock;
    world::BlockId sulfurVent = world::kInvalidBlock;        // glows; toxic fumes nearby
};

DiscoveryBlocks registerDiscoveryBlocks(world::BlockRegistry& registry);

} // namespace dc::game
