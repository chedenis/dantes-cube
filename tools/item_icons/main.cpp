// Placeholder inventory icons for items that have no painted art yet.
//
// Paints the held-item sprite (engine/client/src/held_item.cpp: tools,
// weapons, arrows, feathers) of every item that is not a block and has no
// game/assets/textures/blocks/<item>.png, at 32x32 (each sprite pixel 2x2,
// alpha 0 or 255), and prints the names it wrote. Painted art replaces these
// files later (tools/texgen/prepare_icons.py). Add the new names to
// textures.json ("layers", "cutout", "painted") after the existing icons.
//
//   dc_item_icons --content game/assets/data/content.dcc --out game/assets/textures/blocks [--force]

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "blocks.hpp"
#include "held_item.hpp"
#include "item_content.hpp"
#include "dc/core/log.hpp"
#include "render_internal.hpp"

using namespace dc;
namespace stdfs = std::filesystem;

int main(int argc, char** argv) {
    std::string contentPath, outDir;
    bool force = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--content" && i + 1 < argc)
            contentPath = argv[++i];
        else if (a == "--out" && i + 1 < argc)
            outDir = argv[++i];
        else if (a == "--force")
            force = true;
        else {
            DC_LOG_ERROR("usage: dc_item_icons --content FILE --out DIR [--force]");
            return EXIT_FAILURE;
        }
    }
    if (contentPath.empty() || outDir.empty()) {
        DC_LOG_ERROR("usage: dc_item_icons --content FILE --out DIR [--force]");
        return EXIT_FAILURE;
    }
    world::BlockRegistry blocks;
    game::registerGameBlocks(blocks);
    const std::shared_ptr<const items::Content> content = game::loadGameContent(blocks, contentPath);
    if (!content) {
        DC_LOG_ERROR("cannot load {}", contentPath);
        return EXIT_FAILURE;
    }
    constexpr u32 kScale = 2, kSide = client::kSpriteSize * kScale;
    for (usize id = 1; id < content->items.size(); ++id) {
        const items::ItemDesc& d = content->items.info(static_cast<items::ItemId>(id));
        if (d.block != world::kInvalidBlock)
            continue;
        const stdfs::path path = stdfs::path(outDir) / (d.name + ".png");
        if (!force && stdfs::exists(path))
            continue;
        const client::HeldSprite s = client::heldItemSprite(d);
        if (!s.pattern)
            continue; // plain materials want painted art, not a lump
        std::vector<u8> rgba(static_cast<usize>(kSide) * kSide * 4, 0);
        for (u32 y = 0; y < kSide; ++y)
            for (u32 x = 0; x < kSide; ++x) {
                const u32 c = client::heldSpritePixel((*s.pattern)[y / kScale][x / kScale], s.material);
                if (c == 0)
                    continue;
                u8* p = &rgba[(static_cast<usize>(y) * kSide + x) * 4];
                p[0] = static_cast<u8>(c);
                p[1] = static_cast<u8>(c >> 8);
                p[2] = static_cast<u8>(c >> 16);
                p[3] = 255;
            }
        if (!render::writePng(path, kSide, kSide, rgba)) {
            DC_LOG_ERROR("cannot write {}", path.string());
            return EXIT_FAILURE;
        }
        std::printf("%s\n", d.name.c_str());
    }
    return EXIT_SUCCESS;
}
