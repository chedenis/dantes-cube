#include "hell_blocks.hpp"

namespace dc::game {

HellBlocks registerHellBlocks(world::BlockRegistry& r) {
    using world::BlockDesc;
    HellBlocks b;
    // Hardness is Minecraft's x1.5 (docs/gameplay-plan.md): nether bricks 2 -> 3.
    BlockDesc brick = BlockDesc::uniform("hell_brick", "hell_brick");
    brick.hardness = 3.0f;
    b.hellBrick = r.add(brick);
    BlockDesc cracked = BlockDesc::uniform("cracked_hell_brick", "cracked_hell_brick");
    cracked.hardness = 3.0f;
    b.crackedHellBrick = r.add(cracked);
    BlockDesc lantern = BlockDesc::uniform("hell_lantern", "hell_lantern");
    lantern.hardness = 5.25f; // like the other lanterns
    lantern.opaque = false;
    lantern.lightEmission = 14;
    b.hellLantern = r.add(lantern);
    BlockDesc abyss = BlockDesc::uniform("abyss_stone", "abyss_stone");
    abyss.hardness = -1.0f; // unbreakable: hell has a bottom
    b.abyssStone = r.add(abyss);
    BlockDesc spawner = BlockDesc::uniform("spawner_cinder_knight", "spawner_cinder_knight");
    spawner.faceTextures[static_cast<u8>(world::Face::PosY)] = "spawner_top";
    spawner.faceTextures[static_cast<u8>(world::Face::NegY)] = "spawner_top";
    spawner.hardness = 7.5f; // like the other spawners
    b.spawnerCinderKnight = r.add(spawner);
    return b;
}

} // namespace dc::game
