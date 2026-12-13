#include "texture_pack.hpp"

#include "dc/render/renderer.hpp"

#include <cmath>
#include <cstring>

#include "dc/core/file.hpp"

namespace dc::render {
namespace {

class Reader {
public:
    explicit Reader(std::span<const u8> b) : m_b(b) {}
    bool ok() const { return m_ok; }
    usize pos() const { return m_pos; }
    template <typename T>
    T get() {
        T v{};
        if (m_pos + sizeof(T) > m_b.size()) {
            m_ok = false;
            return v;
        }
        std::memcpy(&v, m_b.data() + m_pos, sizeof(T)); // little-endian hosts only (x86, ARM)
        m_pos += sizeof(T);
        return v;
    }
    std::span<const u8> bytes(usize n) {
        if (m_pos + n > m_b.size()) {
            m_ok = false;
            return {};
        }
        auto s = m_b.subspan(m_pos, n);
        m_pos += n;
        return s;
    }
    void align4() { m_pos = (m_pos + 3) & ~usize{3}; }

private:
    std::span<const u8> m_b;
    usize m_pos = 0;
    bool m_ok = true;
};

template <typename T>
void put(std::vector<u8>& out, T v) {
    const auto* p = reinterpret_cast<const u8*>(&v);
    out.insert(out.end(), p, p + sizeof(T));
}

f32 srgbToLinear(u8 c8) {
    const f32 c = static_cast<f32>(c8) / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

} // namespace

std::optional<TexturePack> parseDcta(std::span<const u8> bytes) {
    Reader r(bytes);
    const auto magic = r.bytes(4);
    if (!r.ok() || std::memcmp(magic.data(), "DCTA", 4) != 0)
        return std::nullopt;
    const u32 version = r.get<u32>();
    TexturePack p;
    p.width = r.get<u32>();
    p.height = r.get<u32>();
    const u32 layers = r.get<u32>();
    p.mipCount = r.get<u32>();
    const u32 format = r.get<u32>();
    if (!r.ok() || (version != 1 && version != 2) || format != 1 || p.width == 0 || p.height == 0 ||
        p.width > 4096 || p.height > 4096 || layers == 0 || layers > 4096 || p.mipCount == 0 || p.mipCount > 13)
        return std::nullopt;
    p.stems.resize(layers);
    for (u32 i = 0; i < layers; ++i) {
        const u16 len = r.get<u16>();
        const auto s = r.bytes(len);
        if (!r.ok())
            return std::nullopt;
        p.stems[i].assign(reinterpret_cast<const char*>(s.data()), s.size());
    }
    r.align4();
    p.layers.resize(layers);
    if (version >= 2) {
        for (u32 i = 0; i < layers; ++i) {
            TextureLayerInfo& l = p.layers[i];
            l.flags = r.get<u8>();
            l.tint = r.get<u8>();
            l.variantCount = r.get<u8>();
            (void)r.get<u8>();
            l.firstVariant = r.get<u32>();
        }
        const u32 tints = r.get<u32>();
        if (!r.ok() || tints > 256)
            return std::nullopt;
        p.tints.resize(tints);
        for (TextureTint& t : p.tints) {
            t.r = r.get<u8>();
            t.g = r.get<u8>();
            t.b = r.get<u8>();
            t.mid = r.get<u8>();
        }
        const u32 variants = r.get<u32>();
        if (!r.ok() || variants > 65536)
            return std::nullopt;
        p.variants.resize(variants);
        for (TextureVariant& v : p.variants) {
            v.layer = r.get<u16>();
            v.weight = r.get<u16>();
        }
        for (const TextureLayerInfo& l : p.layers)
            if (l.variantCount > 0 && l.firstVariant + l.variantCount > variants)
                return std::nullopt;
        for (const TextureVariant& v : p.variants)
            if (v.layer >= layers)
                return std::nullopt;
    }
    usize total = 0;
    u32 w = p.width, h = p.height;
    for (u32 m = 0; m < p.mipCount; ++m) {
        total += static_cast<usize>(w) * h * 4 * layers;
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    const auto px = r.bytes(total);
    if (!r.ok())
        return std::nullopt;
    p.pixels.assign(px.begin(), px.end());
    return p;
}

std::optional<TexturePack> readDcta(const std::filesystem::path& path) {
    const auto bytes = fs::readBinary(path);
    if (!bytes)
        return std::nullopt;
    return parseDcta(std::span(reinterpret_cast<const u8*>(bytes->data()), bytes->size()));
}

std::vector<u8> writeDcta(const TexturePack& p) {
    std::vector<u8> out = {'D', 'C', 'T', 'A'};
    for (u32 v : {2u, p.width, p.height, p.layerCount(), p.mipCount, 1u})
        put(out, v);
    for (const std::string& s : p.stems) {
        put(out, static_cast<u16>(s.size()));
        out.insert(out.end(), s.begin(), s.end());
    }
    while (out.size() % 4)
        out.push_back(0);
    for (u32 i = 0; i < p.layerCount(); ++i) {
        const TextureLayerInfo l = i < p.layers.size() ? p.layers[i] : TextureLayerInfo{};
        put(out, l.flags);
        put(out, l.tint);
        put(out, l.variantCount);
        put(out, u8{0});
        put(out, l.firstVariant);
    }
    put(out, static_cast<u32>(p.tints.size()));
    for (const TextureTint& t : p.tints)
        for (u8 c : {t.r, t.g, t.b, t.mid})
            put(out, c);
    put(out, static_cast<u32>(p.variants.size()));
    for (const TextureVariant& v : p.variants) {
        put(out, v.layer);
        put(out, v.weight);
    }
    out.insert(out.end(), p.pixels.begin(), p.pixels.end());
    return out;
}

std::optional<TexturePack> reorderPack(const TexturePack& pack, std::span<const std::string> names) {
    const u32 n = pack.layerCount();
    std::vector<u32> order; // new index -> old index
    std::vector<u32> newOf(n, ~0u);
    order.reserve(n);
    for (const std::string& name : names) {
        u32 found = ~0u;
        for (u32 i = 0; i < n; ++i)
            if (pack.stems[i] == name) {
                found = i;
                break;
            }
        if (found == ~0u)
            return std::nullopt;
        if (newOf[found] == ~0u)
            newOf[found] = static_cast<u32>(order.size());
        order.push_back(found); // a name listed twice gets two copies of its layer
    }
    for (u32 i = 0; i < n; ++i)
        if (newOf[i] == ~0u) {
            newOf[i] = static_cast<u32>(order.size());
            order.push_back(i);
        }
    TexturePack r;
    r.width = pack.width;
    r.height = pack.height;
    r.mipCount = pack.mipCount;
    r.tints = pack.tints;
    r.variants = pack.variants;
    for (TextureVariant& v : r.variants)
        v.layer = static_cast<u16>(newOf[v.layer]);
    for (u32 o : order) {
        r.stems.push_back(pack.stems[o]);
        r.layers.push_back(o < pack.layers.size() ? pack.layers[o] : TextureLayerInfo{});
    }
    usize src = 0;
    u32 w = pack.width, h = pack.height;
    r.pixels.reserve(pack.pixels.size());
    for (u32 m = 0; m < pack.mipCount; ++m) {
        const usize layerBytes = static_cast<usize>(w) * h * 4;
        for (u32 o : order) {
            const auto first = pack.pixels.begin() + static_cast<std::ptrdiff_t>(src + layerBytes * o);
            r.pixels.insert(r.pixels.end(), first, first + static_cast<std::ptrdiff_t>(layerBytes));
        }
        src += layerBytes * n;
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    if (r.variants.size() > 0xFFFF || order.size() > 0xFFFF)
        return std::nullopt;
    return r;
}

GpuTextureMeta buildTextureMeta(const TexturePack* pack, u32 layerCount) {
    GpuTextureMeta m;
    for (vec4& t : m.tints)
        t = vec4(1.0f);
    if (pack) {
        for (usize i = 0; i < pack->tints.size() && i < kMaxTints; ++i) {
            const TextureTint& t = pack->tints[i];
            const f32 mid = std::max(srgbToLinear(t.mid), 1e-4f);
            m.tints[i] = vec4(srgbToLinear(t.r) / mid, srgbToLinear(t.g) / mid, srgbToLinear(t.b) / mid, 1.0f);
        }
    }
    m.layers.assign(std::max(layerCount, 1u), glm::uvec4(0));
    if (pack) {
        for (u32 i = 0; i < layerCount && i < pack->layers.size(); ++i) {
            const TextureLayerInfo& l = pack->layers[i];
            const u32 tint = l.tint < kMaxTints ? l.tint : 0u;
            u32 total = 0;
            for (u32 k = 0; k < l.variantCount; ++k)
                total += pack->variants[l.firstVariant + k].weight;
            const u32 count = total > 0 ? l.variantCount : 0u;
            m.layers[i] = glm::uvec4(static_cast<u32>(l.flags) | (tint << 8), l.firstVariant, count, total);
        }
        for (const TextureVariant& v : pack->variants)
            m.variants.emplace_back(v.layer < layerCount ? v.layer : 0u, v.weight);
    }
    if (m.variants.empty())
        m.variants.emplace_back(0u, 1u);
    return m;
}

glm::uvec2 waterLayersOf(const TexturePack* pack) {
    glm::uvec2 r(0);
    if (!pack)
        return r;
    for (u32 i = 0; i < pack->layerCount(); ++i) {
        if (pack->stems[i] == "water" && r.x == 0)
            r.x = i + 1;
        if (pack->stems[i] == "water_lagoon" && r.y == 0)
            r.y = i + 1;
    }
    return r;
}

GpuClimate gpuClimate(const ClimateTint& t, glm::uvec2 waterLayers) {
    GpuClimate g;
    if (!t.enabled)
        return g;
    g.seedsA = glm::uvec4(t.seeds[0], t.seeds[1], t.seeds[2], t.seeds[3]);
    const bool lagoon = waterLayers.x != 0 && waterLayers.y != 0;
    g.seedsB = glm::uvec4(t.seeds[4], 1u, lagoon ? waterLayers.x : 0u, lagoon ? waterLayers.y : 0u);
    g.cellA = vec4(t.cellSize[0], t.cellSize[1], t.cellSize[2], t.cellSize[3]);
    g.cellB = vec4(t.cellSize[4], t.warp, t.spawnRadius, 0.0f);
    for (usize i = 0; i < 25; ++i) {
        g.plants[i] = vec4(t.plants[i], 1.0f);
        g.water[i] = vec4(t.water[i], t.lagoon[i]);
    }
    return g;
}

} // namespace dc::render
