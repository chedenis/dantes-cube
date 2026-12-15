#include "armor_view.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/quaternion.hpp>

#include "dc/core/profile.hpp"
#include "held_item.hpp"

namespace dc::client {
namespace {

// Measured from my_dude.glb fitted to height 1 (face at -Z): head x +-0.22,
// y 0.55..0.86 (topknot to 1.0), beard to z -0.23; body x +-0.24 (arms and
// coat to +-0.32) from y 0.15 to 0.55; feet x +-0.24, y 0..0.07. Boxes sit
// a little outside the mesh so they never z-fight with it.
constexpr ArmorBox kHelmet[] = {
    {{-0.240f, 0.785f, -0.205f}, {0.240f, 0.885f, 0.180f}},       // crown
    {{-0.250f, 0.765f, -0.215f}, {0.250f, 0.795f, 0.190f}, -1}, // brow band
    {{-0.245f, 0.600f, 0.000f}, {0.245f, 0.770f, 0.185f}},       // back and cheek guards
    {{-0.030f, 0.885f, -0.120f}, {0.030f, 0.910f, 0.150f}, 1}, // crest
};
constexpr ArmorBox kChest[] = {
    {{-0.262f, 0.300f, -0.212f}, {0.262f, 0.540f, 0.212f}},       // breastplate and back
    {{-0.268f, 0.290f, -0.218f}, {0.268f, 0.320f, 0.218f}, -1}, // belt trim
    {{-0.035f, 0.330f, -0.222f}, {0.035f, 0.500f, -0.200f}, 1},  // centre ridge
    {{-0.200f, 0.505f, -0.220f}, {0.200f, 0.540f, -0.200f}, -1}, // collar
    {{-0.345f, 0.445f, -0.160f}, {-0.215f, 0.545f, 0.160f}},      // pauldrons
    {{0.215f, 0.445f, -0.160f}, {0.345f, 0.545f, 0.160f}},
    {{-0.350f, 0.430f, -0.165f}, {-0.215f, 0.450f, 0.165f}, -1},
    {{0.215f, 0.430f, -0.165f}, {0.350f, 0.450f, 0.165f}, -1},
};
constexpr ArmorBox kLegs[] = {
    {{-0.325f, 0.170f, -0.228f}, {0.325f, 0.290f, 0.228f}},       // tassets over the coat hem
    {{-0.330f, 0.165f, -0.232f}, {0.330f, 0.185f, 0.232f}, -1}, // hem trim
    {{-0.235f, 0.075f, -0.200f}, {-0.025f, 0.170f, 0.175f}},      // leg guards
    {{0.025f, 0.075f, -0.200f}, {0.235f, 0.170f, 0.175f}},
};
constexpr ArmorBox kBoots[] = {
    {{-0.255f, -0.005f, -0.205f}, {-0.015f, 0.085f, 0.150f}, 0, -1},
    {{0.015f, -0.005f, -0.205f}, {0.255f, 0.085f, 0.150f}, 0, 1},
    {{-0.262f, 0.070f, -0.212f}, {-0.010f, 0.095f, 0.158f}, -1, -1}, // cuffs
    {{0.010f, 0.070f, -0.212f}, {0.262f, 0.095f, 0.158f}, -1, 1},
};

u32 scaled(u32 c, f32 k) {
    auto ch = [&](u32 shift) {
        const f32 v = static_cast<f32>((c >> shift) & 0xFFu) * k;
        return static_cast<u32>(std::clamp(v, 0.0f, 255.0f)) << shift;
    };
    return (c & 0xFF000000u) | ch(0) | ch(8) | ch(16);
}

void appendBox(std::vector<render::WorldQuad>& out, const ArmorBox& b, const glm::quat& q, vec3 origin, f32 h,
               vec3 footShift, u32 color, u32 mask) {
    const vec3 lo = b.min * h + footShift, hi = b.max * h + footShift;
    auto world = [&](vec3 p) { return q * p + origin; };
    // Per face: outward normal (avatar space), shade, and corners.
    struct Face {
        vec3 n;
        f32 shade;
    };
    constexpr Face kFaces[6] = {{{1, 0, 0}, 0.80f},  {{-1, 0, 0}, 0.80f}, {{0, 1, 0}, 1.00f},
                                {{0, -1, 0}, 0.62f}, {{0, 0, 1}, 0.88f},  {{0, 0, -1}, 0.94f}};
    for (const Face& f : kFaces) {
        const i32 axis = f.n.x != 0.0f ? 0 : f.n.y != 0.0f ? 1 : 2;
        const i32 u = (axis + 1) % 3, v = (axis + 2) % 3;
        std::array<vec3, 4> c;
        for (u32 k = 0; k < 4; ++k) {
            vec3 p;
            p[axis] = (f.n[axis] > 0.0f ? hi : lo)[axis];
            p[u] = (k == 1 || k == 2) ? hi[u] : lo[u];
            p[v] = (k >= 2) ? hi[v] : lo[v];
            c[k] = p;
        }
        if (glm::dot(glm::cross(c[1] - c[0], c[2] - c[0]), f.n) < 0.0f)
            std::swap(c[1], c[3]); // counter-clockwise seen from outside
        render::WorldQuad wq;
        for (u32 k = 0; k < 4; ++k)
            wq.pos[k] = world(c[k]);
        wq.uv = {vec2(0, 0), vec2(0, 1), vec2(1, 1), vec2(1, 0)};
        wq.texture = render::UiTexture::Solid;
        wq.color = scaled(color, f.shade);
        wq.viewMask = mask;
        out.push_back(wq);
    }
}

// Shield boxes: at the side (board in the y-z plane) and raised (board in
// the x-y plane, in front of the chest).
constexpr ArmorBox kShieldSide[] = {
    {{0.350f, 0.190f, -0.150f}, {0.380f, 0.500f, 0.150f}},        // board
    {{0.345f, 0.180f, -0.160f}, {0.385f, 0.200f, 0.160f}, -1},  // rim
    {{0.345f, 0.490f, -0.160f}, {0.385f, 0.510f, 0.160f}, -1},
    {{0.380f, 0.310f, -0.035f}, {0.405f, 0.380f, 0.035f}, 1},   // boss
};
constexpr ArmorBox kShieldRaised[] = {
    {{0.000f, 0.300f, -0.370f}, {0.320f, 0.610f, -0.340f}},
    {{-0.010f, 0.290f, -0.375f}, {0.330f, 0.310f, -0.335f}, -1},
    {{-0.010f, 0.600f, -0.375f}, {0.330f, 0.620f, -0.335f}, -1},
    {{0.125f, 0.420f, -0.395f}, {0.195f, 0.490f, -0.370f}, 1},
};

} // namespace

std::span<const ArmorBox> armorBoxes(items::ArmorSlot slot) {
    switch (slot) {
    case items::ArmorSlot::Head: return kHelmet;
    case items::ArmorSlot::Chest: return kChest;
    case items::ArmorSlot::Legs: return kLegs;
    case items::ArmorSlot::Feet: return kBoots;
    case items::ArmorSlot::None: break;
    }
    return {};
}

u32 armorColor(const items::ItemDesc& item) {
    // Worn iron reads as steel; the held sprite's near-white is for a small icon.
    if (item.name.starts_with("iron"))
        return 0xFFC0B6AEu; // rgb(174, 182, 192)
    return heldItemSprite(item).material;
}

usize appendWornArmor(std::vector<render::WorldQuad>& out, const items::Content& content,
                      std::span<const u16, 4> worn, const render::ModelInstance& pose, f32 height, u32 viewMask) {
    DC_PROFILE_ZONE();
    if (viewMask == 0)
        return 0;
    const usize before = out.size();
    const glm::quat q(pose.rotation.w, pose.rotation.x, pose.rotation.y, pose.rotation.z);
    const f32 h = height * pose.scale;
    for (u32 slot = 0; slot < worn.size(); ++slot) {
        const items::ItemId id = worn[slot];
        if (id == items::kNoItem || !content.items.valid(id))
            continue;
        const items::ItemDesc& d = content.items.info(id);
        if (!d.isArmor())
            continue;
        const u32 base = armorColor(d);
        const u32 trim = scaled(base, 0.66f), light = scaled(base, 1.22f);
        for (const ArmorBox& b : armorBoxes(d.armor.slot)) {
            vec3 shift(0.0f);
            if (b.foot != 0 && pose.stepHeight > 0.0f) {
                // The same step as model.vert, at the middle of the foot.
                constexpr f32 w = 0.7f;
                const f32 side = b.foot < 0 ? 0.0f : 3.14159265f;
                shift.z = -std::sin(pose.walkPhase + side) * pose.stepHeight * 1.6f * w;
                shift.y = std::max(std::cos(pose.walkPhase + side), 0.0f) * pose.stepHeight * w;
            }
            appendBox(out, b, q, pose.position, h, shift, b.tone < 0 ? trim : b.tone > 0 ? light : base, viewMask);
        }
    }
    return out.size() - before;
}

usize appendShield(std::vector<render::WorldQuad>& out, const items::Content& content, u16 shield, bool raised,
                   const render::ModelInstance& pose, f32 height, u32 viewMask) {
    if (viewMask == 0 || shield == items::kNoItem || !content.items.valid(shield) ||
        !content.items.info(shield).isShield())
        return 0;
    const usize before = out.size();
    const glm::quat q(pose.rotation.w, pose.rotation.x, pose.rotation.y, pose.rotation.z);
    const f32 h = height * pose.scale;
    constexpr u32 kPlank = 0xFF3A6C9Au;  // rgb(154, 108, 58)
    constexpr u32 kIron = 0xFFC0B6AEu;   // rgb(174, 182, 192)
    for (const ArmorBox& b : raised ? std::span<const ArmorBox>(kShieldRaised) : std::span<const ArmorBox>(kShieldSide))
        appendBox(out, b, q, pose.position, h, vec3(0.0f), b.tone == 0 ? kPlank : b.tone < 0 ? scaled(kIron, 0.8f) : kIron,
                  viewMask);
    return out.size() - before;
}

} // namespace dc::client
