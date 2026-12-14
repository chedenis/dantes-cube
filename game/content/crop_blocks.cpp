#include "crop_blocks.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "dc/world/shapes.hpp"
#include "nature_features.hpp"
#include "plant_blocks.hpp"

namespace dc::game {

using world::BlockId;

namespace {

constexpr const char* kCrops[] = {"wheat", "carrot", "potato", "glowberry"};

std::string stageName(const char* crop, u32 stage) {
    std::string n = std::string(crop) + "_crop";
    if (stage > 0)
        n += "_" + std::to_string(stage);
    return n;
}

class CropGrowth final : public sim::GrowthRules {
public:
    explicit CropGrowth(const world::BlockRegistry& r) {
        m_next.assign(r.size(), world::kInvalidBlock);
        m_crop.assign(r.size(), false);
        m_water.assign(r.size(), false);
        for (const char* crop : kCrops) {
            std::array<BlockId, kCropStages> s{};
            bool ok = true;
            for (u32 i = 0; i < kCropStages; ++i) {
                s[i] = r.find(stageName(crop, i)).value_or(world::kInvalidBlock);
                ok = ok && s[i] != world::kInvalidBlock;
            }
            if (!ok)
                continue;
            for (u32 i = 0; i < kCropStages; ++i) {
                m_crop[s[i]] = true;
                if (i + 1 < kCropStages)
                    m_next[s[i]] = s[i + 1];
            }
        }
        m_farmland = r.find("farmland").value_or(world::kInvalidBlock);
        for (usize i = 1; i < r.size(); ++i)
            m_water[i] = r.info(static_cast<BlockId>(i)).fluid == world::Fluid::Water;
    }

    bool grows(BlockId b) const override { return b < m_next.size() && m_next[b] != world::kInvalidBlock; }

    f32 growSeconds(BlockId, f32 roll) const override {
        return kCropStageMinSeconds + (kCropStageMaxSeconds - kCropStageMinSeconds) * std::clamp(roll, 0.0f, 1.0f);
    }

    void grow(const std::function<BlockId(ivec3)>& at, ivec3 pos, BlockId b, u64 seed,
              std::vector<std::pair<ivec3, BlockId>>& out) const override {
        if (!grows(b))
            return;
        const ivec3 soil = pos - ivec3(0, 1, 0);
        if (m_farmland == world::kInvalidBlock || at(soil) != m_farmland)
            return;
        // Dry farmland: one attempt in three advances.
        if (!hydrated(at, soil) && (seed >> 33) % 3 != 0)
            return;
        out.emplace_back(pos, m_next[b]);
    }

    bool canStay(const std::function<BlockId(ivec3)>& at, ivec3 pos, BlockId b) const override {
        if (b >= m_crop.size() || !m_crop[b])
            return true;
        const BlockId below = at(pos - ivec3(0, 1, 0));
        // An unloaded neighbour (kInvalidBlock) never pops a crop.
        return below == world::kInvalidBlock || below == m_farmland;
    }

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

private:
    std::vector<BlockId> m_next; // next stage per block id, kInvalidBlock if it does not grow
    std::vector<bool> m_crop;    // any crop stage (ripe ones too)
    std::vector<bool> m_water;
    BlockId m_farmland = world::kInvalidBlock;
};

// Several rule sets as one: each block belongs to the first set that grows
// it; a block may stay only where every set agrees.
class AllGrowth final : public sim::GrowthRules {
public:
    explicit AllGrowth(std::vector<std::shared_ptr<const sim::GrowthRules>> rules) : m_rules(std::move(rules)) {}

    bool grows(BlockId b) const override { return owner(b) != nullptr; }
    f32 growSeconds(BlockId b, f32 roll) const override {
        const sim::GrowthRules* r = owner(b);
        return r ? r->growSeconds(b, roll) : 60.0f;
    }
    void grow(const std::function<BlockId(ivec3)>& at, ivec3 pos, BlockId b, u64 seed,
              std::vector<std::pair<ivec3, BlockId>>& out) const override {
        if (const sim::GrowthRules* r = owner(b))
            r->grow(at, pos, b, seed, out);
    }
    bool canStay(const std::function<BlockId(ivec3)>& at, ivec3 pos, BlockId b) const override {
        return std::all_of(m_rules.begin(), m_rules.end(), [&](const auto& r) { return r->canStay(at, pos, b); });
    }

private:
    const sim::GrowthRules* owner(BlockId b) const {
        for (const auto& r : m_rules)
            if (r->grows(b))
                return r.get();
        return nullptr;
    }
    std::vector<std::shared_ptr<const sim::GrowthRules>> m_rules;
};

} // namespace

CropBlocks registerCropBlocks(world::BlockRegistry& r) {
    const auto add = [&](const char* crop, u32 stage) {
        const std::string name = stageName(crop, stage);
        if (auto id = r.find(name))
            return *id;
        world::BlockDesc d = world::BlockDesc::uniform(name, name);
        d.shape = world::BlockShape::Cross;
        d.solid = false;
        d.opaque = false;
        d.cutout = true;
        d.hardness = 0.0f;
        if (std::string_view(crop) == "glowberry" && stage + 1 == kCropStages)
            d.lightEmission = 9;
        return world::addShapedFamily(r, d);
    };
    CropBlocks c;
    // Crop by crop, stage by stage: the texture layers follow this order.
    for (u32 s = 0; s < kCropStages; ++s)
        c.wheat[s] = add("wheat", s);
    for (u32 s = 0; s < kCropStages; ++s)
        c.carrot[s] = add("carrot", s);
    for (u32 s = 0; s < kCropStages; ++s)
        c.potato[s] = add("potato", s);
    for (u32 s = 0; s < kCropStages; ++s)
        c.glowberry[s] = add("glowberry", s);
    return c;
}

std::shared_ptr<const sim::GrowthRules> makeCropGrowth(const world::BlockRegistry& registry) {
    return std::make_shared<CropGrowth>(registry);
}

std::shared_ptr<const sim::GrowthRules> makeGameGrowth(const world::BlockRegistry& registry) {
    return std::make_shared<AllGrowth>(
        std::vector<std::shared_ptr<const sim::GrowthRules>>{makeTreeGrowth(registry), makeCropGrowth(registry),
                                                              makePlantGrowth(registry)});
}

} // namespace dc::game
