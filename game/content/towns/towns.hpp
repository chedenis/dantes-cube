#pragma once
// Procedurally generated surface towns (game content, headless).
//
// TownPass is a worldgen::FeaturePass: add it to the Sim through
// SimConfig::featurePasses (or Generator::addFeaturePass in tools and tests).
// Towns sit on a coarse grid of cells; whether a cell has a town, where its
// plaza is and what it looks like depend only on the seed and the cell, and a
// town is stamped chunk by chunk, so it comes out whole whichever chunk is
// generated first.
//
// The home town is always centred on the origin (where the Sim spawns players)
// and its plaza sits at max(Generator::surfaceHeight(0, 0), seaLevel + 1): dry,
// level and open to the sky, so the spawn lands on it.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/signs.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::game {

enum class TownStyle : u8 {
    Timber,    // plaster and timber frames under thatch: the cheerful village
    Fortress,  // stone bricks, red clay tiles, a ring wall with gates
    Blackwood, // dark timber and slate: small, gloomy hamlets far from spawn
    Desert,    // sandstone walls, terracotta roofs, sand plazas: desert, badlands and savanna
    Alpine,    // pine log cabins under shingles, snowy ground: taiga and snowy plains
};
inline constexpr usize kTownStyleCount = 5;

enum class TownSize : u8 { Hamlet, Village, Town };

// Shop: where a shopkeeper stands behind the counter; Counter: where a
// customer stands in front of it.
enum class PoiKind : u8 { Well, Market, Door, Church, Bench, Lantern, Bed, Shop, Counter };

struct TownPoi {
    ivec3 pos{0}; // air voxel to stand in
    PoiKind kind = PoiKind::Door;
};

// A standing sign the town puts up where a road leaves the plaza, its text
// facing travellers coming in along that road.
struct TownSign {
    ivec3 pos{0};                        // the sign's voxel (on the ground)
    world::BlockId block = world::kAir;  // the standing sign variant that faces outward
    world::SignLines lines;
};

struct TownInfo {
    ivec2 cell{0};            // grid cell that owns the town
    ivec3 centre{0};          // plaza ground block (top solid voxel) at the town centre
    TownStyle style = TownStyle::Timber;
    TownSize size = TownSize::Village;
    i32 radius = 0;           // flattened, built-up disc; terrain blends back over `blend` more metres
    i32 blend = 0;
    ivec3 cellarEntrance{0};  // top step of the church cellar stairs (air above it)
    ivec3 cryptGate{0};       // centre of the sealed gate at the bottom: the way down toward hell
    std::vector<TownPoi> pois;
    std::string name;             // deterministic, at most world::kSignLineChars letters
    std::vector<TownSign> signs;  // welcome signs (none if the registry has no sign blocks)
};

struct TownParams {
    i32 cellSize = 768;       // metres per town cell (one town at most per cell)
    f32 townChance = 0.45f;   // chance a cell (other than the home cell) holds a town
    i32 maxSlope = 16;        // reject sites whose ground varies more than this across the town
    i32 gloomyDistance = 1500; // Blackwood hamlets only appear this far from the origin
    bool homeTown = true;     // always build a town at the origin
};

class TownPass final : public worldgen::FeaturePass {
public:
    // Looks up every block it needs by name, falling back to blocks that exist
    // (planks, cobblestone, core blocks), so it works with any registry.
    explicit TownPass(const world::BlockRegistry& registry, const TownParams& params = {});
    ~TownPass() override;

    void apply(const worldgen::Generator& generator, world::ChunkCoord coord, world::ChunkData& chunk) const override;

    // The town in a cell, if any (deterministic, cached).
    std::optional<TownInfo> townInCell(const worldgen::Generator& generator, ivec2 cell) const;

    // Towns whose centre is within `radius` metres (XZ) of `xz`, nearest first.
    std::vector<TownInfo> townsNear(const worldgen::Generator& generator, ivec2 xz, i32 radius) const;

    // Text of the town signs inside `coord` (for SimConfig::generatedSigns).
    void signsInChunk(const worldgen::Generator& generator, world::ChunkCoord coord,
                      std::vector<world::SignText>& out) const;

    const TownParams& params() const { return m_params; }

    struct Impl;

private:
    TownParams m_params;
    std::unique_ptr<Impl> m_impl;
};

const char* toString(TownStyle style);

// SimConfig::generatedSigns for the towns' welcome signs.
inline std::function<void(const worldgen::Generator&, world::ChunkCoord, std::vector<world::SignText>&)>
townSignSource(std::shared_ptr<const TownPass> towns) {
    return [towns = std::move(towns)](const worldgen::Generator& g, world::ChunkCoord c,
                                      std::vector<world::SignText>& out) { towns->signsInChunk(g, c, out); };
}

// The name of the town planned from `seed` (a hash of the world seed and its
// cell); gloomy styles get gloomier names.
std::string townName(u64 seed, TownStyle style);

} // namespace dc::game
