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
constexpr FigureSpec kSpecs[] = {
    {"villager", 0, "friar.glb", "Brother Alder", "friar", 0.2f, 1.0f, Nod},
    {"villager", 1, "flower_seller.glb", "Marigold", "merchant", 0.1f, 1.0f, Rock}, // cart: shoes only
    {"villager", 2, "courier.glb", "Wren", "courier", 0.2f, 1.0f, Rock},
    {"villager", 3, "guard.glb", "Rowan", "guard", 0.2f, 1.0f, Still},
    {"villager", 4, "lamplighter.glb", "Old Tobin", "lamplighter", 0.2f, 1.0f, Sway},
    {"villager", 5, "gardener.glb", "Pip Bramble", "gardener", 0.2f, 1.0f, Sway},
    {"villager", 6, "weaver.glb", "Elsie", "weaver", 0.2f, 1.0f, Sway},
    {"villager", 7, "miner.glb", "Brom Ironside", "miner", 0.2f, 1.0f, Sway},
    {"villager", 8, "smith.glb", "Garrick", "smith", 0.2f, 1.0f, Still},
    {"villager", 9, "trapper.glb", "Old Hesk", "trapper", 0.2f, 1.0f, Nod},
    {"chicken", 0, "chicken.glb", "Chicken", "chicken", 0.096f, 3.0f, Peck},
};

} // namespace

std::span<const FigureSpec> townsfolkSpecs() { return kSpecs; }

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
    }

    switch (p.anim) {
    case Anim::Talk: // chatting: nods and a little turn of the shoulders
        lean += -0.06f * std::max(0.0f, std::sin(t * 5.0f));
        roll += 0.025f * std::sin(t * 2.3f);
        break;
    case Anim::Graze: // pecking (chicken) or bending to look at something
        lean += -0.6f * std::abs(std::sin(t * 4.0f));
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
    i.stepHeight = p.anim == Anim::Dead ? 0.0f : 0.06f * std::min(gait, 1.2f) * size;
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
