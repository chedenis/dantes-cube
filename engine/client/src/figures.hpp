#pragma once
// Figures: creatures drawn as glTF models instead of boxes. The townsfolk
// (villager variants 0..14) and the chicken come from
// game/assets/models/townsfolk/*.glb, made by tools/voxgen/townsfolk.py; the
// deer (fawn) and the rabbit are Ches's Tripo models, cleaned up by
// tools/blender/fix_deer.py and fix_rabbit.py. Like
// the player avatar they are static meshes; the life comes from the pose
// (waddle, bob, lean, nod, peck) and the foot band that steps in the shader.
// Without the files every creature stays a box model.

#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/creatures/model.hpp"
#include "dc/render/model.hpp"
#include "dc/render/renderer.hpp"

namespace dc::client {

// How a figure stands around when it isn't walking: flavour for its role.
enum class FigureIdle : u8 {
    Sway,  // a slow side-to-side sway (most townsfolk)
    Still, // barely moves (the guard on duty)
    Rock,  // rocks heel to toe (merchant calling out, courier eager to go)
    Nod,   // slow head-down nods (the friar at prayer, the old trapper dozing)
    Peck,  // bobs down to peck the ground now and then (chicken)
    Graze, // a four-legged grazer: small slow dips, never a deep tip (deer, rabbit)
};

// Which skin and hair colours a figure is drawn with (recolouring the
// texels the generator marks as skin and hair).
enum class FigureLooks : u8 {
    Fixed, // as modelled (animals)
    Any,   // any natural skin tone and hair colour
    Elder, // any skin tone; grey, silver or white hair
};

struct FigureSpec {
    std::string_view archetype; // creature archetype name
    u8 variant;                 // EntityState::variant (palette index) it draws
    std::string_view file;      // under the townsfolk model folder
    std::string_view name;      // display name
    std::string_view role;      // what they do in town
    f32 footHeight;             // metres of the model that step (legs, shoes)
    f32 strideScale;            // walk-phase multiplier (short legs step faster)
    FigureIdle idle;
    FigureLooks looks;          // which skin and hair colours it may get
};

// Villager variant i is townsfolk i; the order matches the villager palettes in
// engine/creatures/src/roster.cpp and the CHARACTERS list in the generator.
std::span<const FigureSpec> townsfolkSpecs();

// ModelInstance::recolor for one figure: a skin tone and hair colour picked
// from natural sets by a stable seed (the entity id, so every client sees the
// same person). 0 for FigureLooks::Fixed.
u32 figureRecolor(const FigureSpec& spec, u64 seed);

struct FigurePose {
    vec3 feet{0.0f};
    f32 yaw = 0.0f;
    f32 speed = 0.0f;     // horizontal m/s
    f32 walkPhase = 0.0f; // radians, from the interpolator (~7 per metre)
    f32 hurt = 0.0f;      // 0..1
    f32 time = 0.0f;      // seconds, desynchronised per entity
    creatures::Anim anim = creatures::Anim::Idle;
    u32 recolor = 0;      // figureRecolor()
};

// Pure: the model instance for one figure this frame.
render::ModelInstance poseFigure(render::ModelId model, const FigureSpec& spec, const FigurePose& pose, f32 height);

class FigureModels {
public:
    // Loads and uploads every townsfolk model found in folder (native size and
    // facing: the generator already writes metres, feet at the origin, facing
    // -Z). Returns how many loaded; missing files are skipped with a warning.
    usize load(render::Renderer& renderer, const std::filesystem::path& folder);

    struct Entry {
        render::ModelId model = render::kNoModel;
        const FigureSpec* spec = nullptr;
        f32 height = 0.0f;
    };
    // The model for an entity, or nullptr when it is drawn as boxes.
    const Entry* find(creatures::ArchetypeId archetype, u8 variant) const;
    bool empty() const { return m_entries.empty(); }

private:
    struct Slot {
        creatures::ArchetypeId archetype;
        u8 variant;
        Entry entry;
    };
    std::vector<Slot> m_entries;
    // Archetypes with a single model (animals) draw it for every variant.
    std::vector<creatures::ArchetypeId> m_anyVariant;
};

} // namespace dc::client
