#include "figures.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <glm/gtc/quaternion.hpp>

#include "dc/assets/gltf.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"

namespace dc::client {

namespace {

using enum FigureIdle;

// Villager variant i = townsfolk i. Append only (variants are on the wire).
constexpr FigureLooks kAny = FigureLooks::Any, kElder = FigureLooks::Elder;
constexpr FigureSpec kSpecs[] = {
    {"villager", 0, "friar.glb", "Brother Alder", "friar", 0.2f, 1.0f, Nod, kAny},
    {"villager", 1, "flower_seller.glb", "Marigold", "merchant", 0.1f, 1.0f, Rock, kAny}, // cart: shoes only
    {"villager", 2, "courier.glb", "Wren", "courier", 0.2f, 1.0f, Rock, kAny},
    {"villager", 3, "guard.glb", "Rowan", "guard", 0.2f, 1.0f, Still, kAny},
    {"villager", 4, "lamplighter.glb", "Old Tobin", "lamplighter", 0.2f, 1.0f, Sway, kElder},
    {"villager", 5, "gardener.glb", "Pip Bramble", "gardener", 0.2f, 1.0f, Sway, kElder},
    {"villager", 6, "weaver.glb", "Elsie", "weaver", 0.2f, 1.0f, Sway, kAny},
    {"villager", 7, "miner.glb", "Brom Ironside", "miner", 0.2f, 1.0f, Sway, kAny},
    {"villager", 8, "smith.glb", "Garrick", "smith", 0.2f, 1.0f, Still, kAny},
    {"villager", 9, "trapper.glb", "Old Hesk", "trapper", 0.2f, 1.0f, Nod, kElder},
    {"villager", 10, "tinker.glb", "Tibbs", "tinker", 0.2f, 1.0f, Rock, kAny},
    {"villager", 11, "herbalist.glb", "Fennel", "herbalist", 0.2f, 1.0f, Sway, kAny},
    {"villager", 12, "hunter.glb", "Ayo", "hunter", 0.2f, 1.0f, Still, kAny},
    {"villager", 13, "apothecary.glb", "Juniper", "apothecary", 0.2f, 1.0f, Sway, kAny},
    {"villager", 14, "mayor.glb", "Mayor Aldous", "mayor", 0.2f, 1.0f, Nod, kElder},
    // Ches's Tripo chicken (tools/blender/fit_creatures.sh, like the rest below).
    {"chicken", 0, "chicken.glb", "Chicken", "chicken", 0.11f, 3.0f, Peck, FigureLooks::Fixed},
    // Ches's Tripo deer (tools/blender/fix_deer.py): legs are the bottom 0.3 m.
    {"fawn", 0, "deer.glb", "Deer", "deer", 0.22f, 1.6f, Graze, FigureLooks::Fixed},
    // Ches's Tripo rabbit (tools/blender/fix_rabbit.py): 0.45 m to the ear tips.
    {"rabbit", 0, "rabbit.glb", "Rabbit", "rabbit", 0.06f, 2.6f, Graze, FigureLooks::Fixed},
    // Ches's Tripo creatures, fitted by tools/blender/fit_creatures.sh to the
    // hitbox heights in roster.cpp. One model per archetype, so it is drawn
    // for every palette variant. Swimmers and fliers have no stepping feet.
    {"duck", 0, "duck.glb", "Duck", "duck", 0.11f, 3.0f, Peck, FigureLooks::Fixed},
    {"hedgehog", 0, "hedgehog.glb", "Hedgehog", "hedgehog", 0.05f, 3.2f, Graze, FigureLooks::Fixed},
    {"frog", 0, "frog.glb", "Frog", "frog", 0.05f, 2.0f, Still, FigureLooks::Fixed},
    {"crab", 0, "crab.glb", "Crab", "crab", 0.07f, 3.4f, Still, FigureLooks::Fixed},
    {"minnow", 0, "minnow.glb", "Minnow", "minnow", 0.0f, 1.0f, Still, FigureLooks::Fixed},
    {"reef_fish", 0, "reef_fish.glb", "Reef fish", "reef fish", 0.0f, 1.0f, Still, FigureLooks::Fixed},
    {"pufferfish", 0, "pufferfish.glb", "Pufferfish", "pufferfish", 0.0f, 1.0f, Still, FigureLooks::Fixed},
    {"jellyfish", 0, "jellyfish.glb", "Jellyfish", "jellyfish", 0.0f, 1.0f, Sway, FigureLooks::Fixed},
    {"bat", 0, "bat.glb", "Bat", "bat", 0.0f, 1.0f, Still, FigureLooks::Fixed},
    {"cave_newt", 0, "cave_newt.glb", "Cave newt", "cave newt", 0.04f, 3.0f, Still, FigureLooks::Fixed},
    {"ash_imp", 0, "ash_imp.glb", "Ash imp", "ash imp", 0.16f, 1.2f, Rock, FigureLooks::Fixed},
    {"gloomling", 0, "gloomling.glb", "Gloomling", "gloomling", 0.12f, 1.3f, Sway, FigureLooks::Fixed},
    {"bone_knight", 0, "bone_knight.glb", "Bone knight", "bone knight", 0.22f, 1.0f, Still, FigureLooks::Fixed},
};

struct Rgb {
    u8 r, g, b;
};
// Natural skin tones, fair to deep.
constexpr Rgb kSkin[] = {{0xf6, 0xd8, 0xc4}, {0xf0, 0xc8, 0xa8}, {0xe6, 0xb5, 0x8f}, {0xd6, 0x9f, 0x78},
                         {0xc0, 0x86, 0x5e}, {0xa2, 0x6b, 0x47}, {0x82, 0x54, 0x36}, {0x63, 0x3e, 0x28},
                         {0x4a, 0x2e, 0x1e}};
// Hair: black, browns, auburn, red, blondes, grey, white.
constexpr Rgb kHair[] = {{0x1b, 0x17, 0x16}, {0x2e, 0x21, 0x1a}, {0x4a, 0x30, 0x1f}, {0x6e, 0x48, 0x2c},
                         {0x8a, 0x3b, 0x1f}, {0xc8, 0x5a, 0x26}, {0xd8, 0x9e, 0x62}, {0xe6, 0xc2, 0x6c},
                         {0xef, 0xe0, 0xb4}, {0x8f, 0x90, 0x93}, {0xee, 0xea, 0xe2}};
constexpr Rgb kElderHair[] = {{0x8f, 0x90, 0x93}, {0xb6, 0xb6, 0xb4}, {0xd6, 0xd5, 0xd0}, {0xef, 0xec, 0xe6}};

u64 mixSeed(u64 x) { // splitmix64 finaliser
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

u32 pack(Rgb c) { return render::packRgb565(c.r, c.g, c.b); }


} // namespace

std::span<const FigureSpec> townsfolkSpecs() { return kSpecs; }


u32 figureRecolor(const FigureSpec& spec, u64 seed) {
    if (spec.looks == FigureLooks::Fixed)
        return 0;
    const u64 h = mixSeed(seed);
    const Rgb skin = kSkin[h % std::size(kSkin)];
    const Rgb hair = spec.looks == FigureLooks::Elder ? kElderHair[(h >> 20) % std::size(kElderHair)]
                                                       : kHair[(h >> 20) % std::size(kHair)];
    return pack(skin) | (pack(hair) << 16);
}

render::ModelInstance poseFigure(render::ModelId model, const FigureSpec& spec, const FigurePose& p, f32 height) {
    using creatures::Anim;
    const f32 size = std::max(height, 0.05f) / 1.8f; // amplitudes scale with the figure
    const f32 phase = p.walkPhase * spec.strideScale;
    const bool moving = p.anim == Anim::Walk || p.anim == Anim::Run || p.anim == Anim::Hop;
    // Villagers walk ~1.3 m/s; chickens are quick little steppers.
    const f32 gait = moving ? std::clamp(p.speed / (1.3f * std::sqrt(size)), 0.35f, 1.5f) : 0.0f;
    const f32 still = 1.0f - std::min(gait, 1.0f);
    const f32 t = p.time;

    f32 roll = 0.10f * gait * std::sin(phase);
    f32 lean = -0.04f * gait - (p.anim == Anim::Run ? 0.10f : 0.0f);
    f32 bob = 0.045f * gait * std::abs(std::cos(phase)) * size;
    f32 sink = 0.0f;
    if (p.anim == Anim::Hop)
        bob += 0.12f * size * std::abs(std::sin(phase * 0.5f));

    // Idle flavour (fades out as the figure starts walking).
    switch (spec.idle) {
    case Sway: roll += 0.02f * std::sin(t * 1.6f) * still; break;
    case Still: roll += 0.006f * std::sin(t * 1.1f) * still; break;
    case Rock: lean += 0.035f * std::sin(t * 2.4f) * still; break;
    case Nod: lean += -0.05f * (0.5f + 0.5f * std::sin(t * 0.9f)) * still; break;
    case Peck: {
        // Every few seconds, two quick pecks at the ground.
        const f32 cycle = std::fmod(t, 3.2f);
        const f32 peck = cycle < 0.8f ? std::abs(std::sin(cycle * 2.0f * std::numbers::pi_v<f32> * 1.25f)) : 0.0f;
        lean += -0.55f * peck * still;
        roll += 0.03f * std::sin(t * 2.1f) * still;
        break;
    }
    case Graze: {
        // Now and then a slow dip, as if nosing the grass. A four-legged body
        // tips about its feet, so it stays small.
        const f32 cycle = std::fmod(t, 5.0f);
        const f32 dip = cycle < 1.6f ? std::sin(cycle / 1.6f * std::numbers::pi_v<f32>) : 0.0f;
        lean += -0.12f * dip * still;
        roll += 0.008f * std::sin(t * 1.3f) * still;
        break;
    }
    }

    switch (p.anim) {
    case Anim::Talk: // chatting: nods and a little turn of the shoulders
        lean += -0.06f * std::max(0.0f, std::sin(t * 5.0f));
        roll += 0.025f * std::sin(t * 2.3f);
        break;
    case Anim::Graze: // pecking (chicken), bending to look at something, or nibbling grass (deer)
        lean += spec.idle == Graze ? -0.06f - 0.04f * std::abs(std::sin(t * 3.0f))
                                   : -0.6f * std::abs(std::sin(t * 4.0f));
        break;
    case Anim::Hide: // crouch down (chickens hunker, people duck)
        lean += -0.15f;
        sink = 0.08f * size;
        break;
    case Anim::Attack: lean += -0.25f * std::abs(std::sin(t * 9.0f)); break;
    case Anim::Hurt: roll += 0.08f * std::sin(t * 30.0f); break;
    case Anim::Dead: // keel over onto the side
        roll = 1.45f;
        lean = 0.0f;
        bob = 0.0f;
        break;
    case Anim::Sleep: // lie on the back in bed, chest rising and falling
        lean = 1.5f;
        roll = 0.0f;
        bob = 0.22f * size + 0.01f * size * std::sin(t * 1.3f);
        break;
    default: break;
    }

    const quat q = glm::angleAxis(p.yaw, vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(lean, vec3(1.0f, 0.0f, 0.0f)) *
                   glm::angleAxis(roll, vec3(0.0f, 0.0f, 1.0f));
    render::ModelInstance i;
    i.model = model;
    i.rotation = vec4(q.x, q.y, q.z, q.w);
    i.position = p.feet + vec3(0.0f, bob - sink, 0.0f);
    i.scale = 1.0f;
    i.hurt = std::clamp(p.hurt, 0.0f, 1.0f);
    i.walkPhase = phase;
    i.recolor = p.recolor;
    i.stepHeight = p.anim == Anim::Dead || p.anim == Anim::Sleep ? 0.0f : 0.06f * std::min(gait, 1.2f) * size;
    return i;
}

usize FigureModels::load(render::Renderer& renderer, const std::filesystem::path& folder) {
    DC_PROFILE_ZONE();
    const creatures::Catalog& catalog = creatures::defaultCatalog();
    m_entries.clear();
    m_anyVariant.clear();
    for (const FigureSpec& spec : kSpecs) {
        const auto archetype = catalog.find(spec.archetype);
        if (!archetype)
            continue;
        const std::filesystem::path path = folder / spec.file;
        assets::LoadError err;
        auto model = assets::loadGltf(path, &err);
        if (!model) {
            DC_LOG_WARN("client: figure {} not loaded ({}); it stays a box model", path.string(), err.message);
            continue;
        }
        static_assert(sizeof(assets::MeshVertex) == sizeof(render::ModelVertex));
        render::ModelMesh mesh;
        mesh.vertices = std::span(reinterpret_cast<const render::ModelVertex*>(model->vertices.data()),
                                  model->vertices.size());
        mesh.indices = model->indices;
        mesh.encodedImage = model->baseColorImage;
        mesh.doubleSided = model->doubleSided;
        mesh.footHeight = spec.footHeight;
        const render::ModelId id = renderer.addModel(mesh);
        if (id == render::kNoModel)
            continue;
        m_entries.push_back({*archetype, spec.variant, {id, &spec, model->boundsMax.y}});
    }
    // Archetypes with exactly one model draw it whatever the variant.
    for (const Slot& s : m_entries) {
        const auto n = std::count_if(m_entries.begin(), m_entries.end(),
                                     [&](const Slot& o) { return o.archetype == s.archetype; });
        if (n == 1)
            m_anyVariant.push_back(s.archetype);
    }
    if (!m_entries.empty())
        DC_LOG_INFO("client: {} townsfolk and animal models from {}", m_entries.size(), folder.string());
    return m_entries.size();
}

const FigureModels::Entry* FigureModels::find(creatures::ArchetypeId archetype, u8 variant) const {
    const bool any = std::find(m_anyVariant.begin(), m_anyVariant.end(), archetype) != m_anyVariant.end();
    for (const Slot& s : m_entries)
        if (s.archetype == archetype && (any || s.variant == variant))
            return &s.entry;
    return nullptr;
}

} // namespace dc::client
