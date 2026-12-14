#include "plant_blocks.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "crop_blocks.hpp"
#include "dc/world/shapes.hpp"

namespace dc::game {

using world::BlockId;

namespace {

const ivec3 kUp(0, 1, 0);
const ivec3 kSides[4] = {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)};

std::string stemName(const char* fruit, u32 stage) {
    std::string n = std::string(fruit) + "_stem";
    if (stage > 0)
        n += "_" + std::to_string(stage);
    return n;
}

class PlantGrowth final : public sim::GrowthRules {
public:
    explicit PlantGrowth(const world::BlockRegistry& r) {
        const auto id = [&](const char* name) { return r.find(name).value_or(world::kInvalidBlock); };
        m_kind.assign(r.size(), Kind::None);
        m_next.assign(r.size(), world::kInvalidBlock);
        m_fruitOf.assign(r.size(), world::kInvalidBlock);
        m_water.assign(r.size(), false);
        for (usize i = 1; i < r.size(); ++i)
            m_water[i] = r.info(static_cast<BlockId>(i)).fluid == world::Fluid::Water;
        m_farmland = id("farmland");
        m_cane = id("sugar_cane");
        if (m_cane != world::kInvalidBlock)
            m_kind[m_cane] = Kind::Cane;
        for (const char* fruit : {"melon", "pumpkin"}) {
            const BlockId f = id(fruit);
            std::array<BlockId, kStemStages> s{};
            bool ok = f != world::kInvalidBlock;
            for (u32 i = 0; i < kStemStages; ++i) {
                s[i] = id(stemName(fruit, i).c_str());
                ok = ok && s[i] != world::kInvalidBlock;
            }
            if (!ok)
                continue;
            for (u32 i = 0; i < kStemStages; ++i) {
                m_kind[s[i]] = i + 1 < kStemStages ? Kind::Stem : Kind::RipeStem;
                m_next[s[i]] = i + 1 < kStemStages ? s[i + 1] : world::kInvalidBlock;
                m_fruitOf[s[i]] = f;
            }
        }
        for (const char* soil : {"grass", "dirt", "sand", "red_sand", "podzol", "mud"})
            if (const BlockId b = id(soil); b != world::kInvalidBlock)
                m_caneSoil.push_back(b);
        for (const char* soil : {"dirt", "grass", "farmland", "podzol", "mud"})
            if (const BlockId b = id(soil); b != world::kInvalidBlock)
                m_fruitSoil.push_back(b);
    }

    bool grows(BlockId b) const override { return kindOf(b) != Kind::None; }

    f32 growSeconds(BlockId b, f32 roll) const override {
        const f32 t = std::clamp(roll, 0.0f, 1.0f);
        if (kindOf(b) == Kind::Cane)
            return kSugarCaneMinSeconds + (kSugarCaneMaxSeconds - kSugarCaneMinSeconds) * t;
        return kStemStageMinSeconds + (kStemStageMaxSeconds - kStemStageMinSeconds) * t;
    }

    void grow(const std::function<BlockId(ivec3)>& at, ivec3 pos, BlockId b, u64 seed,
              std::vector<std::pair<ivec3, BlockId>>& out) const override {
        switch (kindOf(b)) {
        case Kind::None: return;
        case Kind::Cane: {
            // Only the top grows, up to kSugarCaneMaxHeight, and only where it may stand.
            if (at(pos + kUp) != world::kAir || !canStay(at, pos, b))
                return;
            i32 height = 1;
            while (height < kSugarCaneMaxHeight && at(pos - kUp * height) == m_cane)
                ++height;
            if (height < kSugarCaneMaxHeight)
                out.emplace_back(pos + kUp, m_cane);
            return;
        }
        case Kind::Stem:
        case Kind::RipeStem: {
            const ivec3 soil = pos - kUp;
            if (m_farmland == world::kInvalidBlock || at(soil) != m_farmland)
                return;
            // Dry farmland: one attempt in three, as for crops.
            if (!hydrated(at, soil) && (seed >> 33) % 3 != 0)
                return;
            if (kindOf(b) == Kind::Stem) {
                out.emplace_back(pos, m_next[b]);
                return;
            }
            // Ripe: one fruit at a time, on a free spot of soil beside the stem.
            const BlockId fruit = m_fruitOf[b];
            for (const ivec3& d : kSides)
                if (at(pos + d) == fruit)
                    return;
            const u32 first = static_cast<u32>((seed >> 13) % 4);
            for (u32 k = 0; k < 4; ++k) {
                const ivec3 spot = pos + kSides[(first + k) % 4];
                const BlockId ground = at(spot - kUp);
                if (at(spot) == world::kAir &&
                    std::find(m_fruitSoil.begin(), m_fruitSoil.end(), ground) != m_fruitSoil.end()) {
                    out.emplace_back(spot, fruit);
                    return;
                }
            }
            return;
        }
        }
    }

    bool canStay(const std::function<BlockId(ivec3)>& at, ivec3 pos, BlockId b) const override {
        const Kind k = kindOf(b);
        if (k == Kind::None)
            return true;
        const BlockId below = at(pos - kUp);
        if (below == world::kInvalidBlock) // an unloaded neighbour never pops a plant
            return true;
        if (k != Kind::Cane)
            return below == m_farmland;
        if (below == m_cane)
            return true;
        if (std::find(m_caneSoil.begin(), m_caneSoil.end(), below) == m_caneSoil.end())
            return false;
        for (const ivec3& d : kSides) {
            const BlockId w = at(pos - kUp + d);
            if (w == world::kInvalidBlock || (w < m_water.size() && m_water[w]))
                return true;
        }
        return false;
    }

private:
    enum class Kind : u8 { None, Cane, Stem, RipeStem };
    Kind kindOf(BlockId b) const { return b < m_kind.size() ? m_kind[b] : Kind::None; }

    bool hydrated(const std::function<BlockId(ivec3)>& at, ivec3 soil) const {
        for (i32 dy = 0; dy <= 1; ++dy)
            for (i32 dz = -kHydrateReach; dz <= kHydrateReach; ++dz)
                for (i32 dx = -kHydrateReach; dx <= kHydrateReach; ++dx) {
                    const BlockId w = at(soil + ivec3(dx, dy, dz));
                    if (w < m_water.size() && m_water[w])
                        return true;
                }
        return false;
    }

    std::vector<Kind> m_kind;
    std::vector<BlockId> m_next;    // next stem stage
    std::vector<BlockId> m_fruitOf; // fruit per stem stage
    std::vector<bool> m_water;
    std::vector<BlockId> m_caneSoil, m_fruitSoil;
    BlockId m_farmland = world::kInvalidBlock;
    BlockId m_cane = world::kInvalidBlock;
};

} // namespace

PlantBlocks registerPlantBlocks(world::BlockRegistry& r) {
    const auto cross = [&](const std::string& name, const std::string& texture) {
        if (auto id = r.find(name))
            return *id;
        world::BlockDesc d = world::BlockDesc::uniform(name, texture);
        d.shape = world::BlockShape::Cross;
        d.solid = false;
        d.opaque = false;
        d.cutout = true;
        d.hardness = 0.0f;
        return world::addShapedFamily(r, d);
    };
    const auto fruit = [&](const std::string& name) {
        if (auto id = r.find(name))
            return *id;
        world::BlockDesc d;
        d.name = name;
        d.hardness = 1.5f; // Minecraft 1.0 x 1.5 (docs/gameplay-plan.md)
        d.faceTextures = {name + "_side", name + "_side", name + "_top", name + "_top", name + "_side", name + "_side"};
        return r.add(d);
    };
    PlantBlocks p;
    // Texture layers follow this order: sugar_cane, melon_side, melon_top,
    // pumpkin_side, pumpkin_top, then the shared stem stages.
    p.sugarCane = cross("sugar_cane", "sugar_cane");
    p.melon = fruit("melon");
    p.pumpkin = fruit("pumpkin");
    // Melon and pumpkin stems look alike (as in Minecraft): one set of layers.
    for (u32 s = 0; s < kStemStages; ++s)
        p.melonStem[s] = cross(stemName("melon", s), stemName("fruit", s));
    for (u32 s = 0; s < kStemStages; ++s)
        p.pumpkinStem[s] = cross(stemName("pumpkin", s), stemName("fruit", s));
    return p;
}

std::shared_ptr<const sim::GrowthRules> makePlantGrowth(const world::BlockRegistry& registry) {
    return std::make_shared<PlantGrowth>(registry);
}

} // namespace dc::game
