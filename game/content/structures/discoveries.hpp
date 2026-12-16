#pragma once
// Discoverable areas (docs/discoveries.md): thirteen rare, colourful places to
// stumble upon, from the bright surface down to hell.
//
//   Surface        Candy Meadow, Painted Mesa, Autumn Hollow, Glass Dunes, Rainbow Falls
//   Shallow caves  Geode Pockets, Glowshroom Grotto, Crystal Ice Cave
//   Deep caves     Verdigris Vault, Ink Garden, Bone Orchard
//   Hell           Obsidian Glassworks, Sulfur Flats
//
// Surface areas take one chance per surfaceCell x surfaceCell column and are
// picked by the biome there (meadows get candy, forests autumn, deserts glass
// dunes or painted mesas, hillsides rainbow terraces). Cave areas are carved
// caverns, one chance per cell of their stratum. Like every FeaturePass,
// placement is pure: each area is planned from the seed and its cell alone and
// stamped chunk by chunk.
//
// DiscoveryWatcher runs beside the server: it tells a player when they find an
// area ("You found the Candy Meadow!"), poisons players breathing the Sulfur
// Flats' vents (a water breathing potion keeps the fumes out) and burns bare
// feet on molten glass (fire resistance stops it).

#include <array>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/sim/structures.hpp"
#include "dc/world/block.hpp"
#include "dc/worldgen/generator.hpp"
#include "nature_features.hpp"

namespace dc::sim {
class Sim;
}

namespace dc::game {

class TownPass;
class StructurePass;

enum class DiscoveryKind : u8 {
    CandyMeadow,
    PaintedMesa,
    AutumnHollow,
    GlassDunes,
    RainbowFalls,
    GeodePocket,
    GlowshroomGrotto,
    CrystalIceCave,
    VerdigrisVault,
    InkGarden,
    BoneOrchard,
    ObsidianGlassworks,
    SulfurFlats,
    Count
};
inline constexpr usize kDiscoveryKindCount = static_cast<usize>(DiscoveryKind::Count);

// "candy_meadow", ... (tools and commands) and "Candy Meadow", ... (players).
std::string_view toString(DiscoveryKind kind);
std::string_view displayName(DiscoveryKind kind);
std::optional<DiscoveryKind> parseDiscoveryKind(std::string_view name);

struct DiscoveryParams {
    // Surface: one chance per cell x cell column, never within spawnClear of (0, 0).
    i32 surfaceCell = 384;
    f32 surfaceChance = 0.6f;
    i32 spawnClear = 160;
    i32 townMargin = 24;       // metres kept clear around a town's blended disc
    // Geodes: one chance per geodeCell x geodeLayer x geodeCell cell of the stone stratum.
    i32 geodeCell = 80;
    i32 geodeLayer = 40;
    f32 geodeChance = 0.07f;
    // Shallow caverns (grotto or ice cave), one chance per column of the stone stratum.
    i32 shallowCell = 320;
    f32 shallowChance = 0.5f;
    // Deep caverns (vault, ink garden, bone orchard).
    i32 deepCell = 352;
    f32 deepChance = 0.55f;
    // Hell caverns (glassworks, sulfur flats): one chance per column in each
    // circle but the last (the Hollow King's).
    i32 hellCell = 320;
    f32 hellChance = 0.4f;
};

// One planned area.
struct DiscoveryInfo {
    DiscoveryKind kind = DiscoveryKind::CandyMeadow;
    ivec3 centre{0};          // surface areas: ground at the centre; caverns: floor centre
    i32 radius = 0;           // XZ metres from the centre the area covers
    ivec3 lo{0}, hi{0};       // inclusive bounds of every block it writes
    std::vector<sim::GeneratedChest> chests;
};

class DiscoveryPass final : public worldgen::FeaturePass {
public:
    // Looks the blocks up by name (missing ones fall back to stone or are left
    // out). `towns` and `structures` (either may be null) keep surface areas
    // off town ground and ruins.
    explicit DiscoveryPass(const world::BlockRegistry& registry, std::shared_ptr<const TownPass> towns = {},
                           std::shared_ptr<const StructurePass> structures = {}, const DiscoveryParams& params = {});
    ~DiscoveryPass() override;

    void apply(const worldgen::Generator& generator, world::ChunkCoord coord, world::ChunkData& chunk) const override;

    // Every area whose bounds overlap the box [lo, hi] (inclusive).
    std::vector<DiscoveryInfo> areasIn(const worldgen::Generator& generator, ivec3 lo, ivec3 hi) const;

    // The area a voxel stands in, if any (the watcher; HUD).
    std::optional<DiscoveryInfo> areaAt(const worldgen::Generator& generator, ivec3 voxel) const;

    // Surface areas as discs (x, z, radius) for NatureFeatures' ReservedGround.
    std::vector<ivec3> surfaceDiscs(const worldgen::Generator& generator, ivec2 lo, ivec2 hi) const;

    // Loot chests inside `coord` (SimConfig::generatedChests).
    void chestsInChunk(const worldgen::Generator& generator, world::ChunkCoord coord,
                       std::vector<sim::GeneratedChest>& out) const;

    const DiscoveryParams& params() const { return m_params; }

    struct Site;
    struct Plan;
    struct Impl;

private:
    void sitesIn(const worldgen::Generator& generator, ivec3 lo, ivec3 hi, std::vector<Site>& out) const;
    std::shared_ptr<const Plan> planFor(const worldgen::Generator& generator, const Site& site) const;

    DiscoveryParams m_params;
    std::unique_ptr<Impl> m_impl;
};

// Ground kept free of trees: towns, ruins and the surface areas. Any may be null.
ReservedGround worldReservedGround(std::shared_ptr<const TownPass> towns,
                                   std::shared_ptr<const StructurePass> structures,
                                   std::shared_ptr<const DiscoveryPass> discoveries);

// SimConfig::generatedChests for the Verdigris Vault's chests.
sim::GeneratedChestSource discoveryChestSource(std::shared_ptr<const DiscoveryPass> discoveries);

// Runs on the server's thread after each Server::update: announces areas as
// players find them and applies the hazards of the hell areas.
class DiscoveryWatcher {
public:
    DiscoveryWatcher(std::shared_ptr<const DiscoveryPass> discoveries, const world::BlockRegistry& registry);
    void update(sim::Sim& sim, f32 dt);

private:
    struct PlayerState {
        f32 untilCheck = 0.0f;
        bool warnedFumes = false;
        bool warnedHeat = false;
        std::unordered_set<u64> found; // areas this player has been told about
    };
    std::shared_ptr<const DiscoveryPass> m_discoveries;
    world::BlockId m_vent = world::kInvalidBlock;
    world::BlockId m_molten = world::kInvalidBlock;
    std::unordered_map<u32, PlayerState> m_players;
};

} // namespace dc::game
