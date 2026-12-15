// Posing box models: one rotation per bone from the animation state, applied
// around each part's pivot, then the whole model is turned to the entity's
// yaw (and pitch for swimmers and fliers) and placed at its feet.

#include "dc/creatures/model.hpp"

#include <cmath>

#include <glm/gtc/quaternion.hpp>

namespace dc::creatures {
namespace {

u32 tint(u32 c, f32 hurt) {
    if (hurt <= 0.0f)
        return c;
    const auto ch = [&](u32 shift) { return static_cast<f32>((c >> shift) & 0xFFu); };
    const auto mix = [&](f32 a, f32 b) { return static_cast<u32>(glm::clamp(a + (b - a) * hurt * 0.7f, 0.0f, 255.0f)); };
    return mix(ch(0), 255.0f) | (mix(ch(8), 40.0f) << 8) | (mix(ch(16), 40.0f) << 16) | (c & 0xFF000000u);
}

quat axisAngle(vec3 axis, f32 angle) { return glm::angleAxis(angle, axis); }

struct Pose {
    std::array<quat, static_cast<usize>(Bone::Count)> bone;
    vec3 bodyOffset{0.0f};
    vec3 bodyScale{1.0f};
    f32 roll = 0.0f;
    f32 sitTilt = 0.0f; // radians, nose up (sitting)
};

Pose computePose(const PoseInput& in) {
    Pose p;
    p.bone.fill(quat(1.0f, 0.0f, 0.0f, 0.0f));
    const vec3 X(1, 0, 0), Y(0, 1, 0), Z(0, 0, 1);
    const f32 t = in.time;
    const f32 ph = in.walkPhase;
    f32 legAmp = 0.0f;
    switch (in.anim) {
    case Anim::Walk: legAmp = 0.6f; break;
    case Anim::Run: legAmp = 0.95f; break;
    case Anim::Attack: legAmp = 0.3f; break;
    default: break;
    }
    const f32 swing = std::sin(ph) * legAmp;
    auto set = [&](Bone b, quat q) { p.bone[static_cast<usize>(b)] = q; };
    set(Bone::LegFrontLeft, axisAngle(X, swing));
    set(Bone::LegBackRight, axisAngle(X, swing));
    set(Bone::LegFrontRight, axisAngle(X, -swing));
    set(Bone::LegBackLeft, axisAngle(X, -swing));
    set(Bone::ArmLeft, axisAngle(X, -swing * 0.8f));
    set(Bone::ArmRight, axisAngle(X, swing * 0.8f));

    // Head: breathe, graze, nod while talking, look up/down for players.
    const bool tilts = in.anim == Anim::Swim || in.anim == Anim::Fly;
    f32 headPitch = std::sin(t * 1.7f) * 0.05f + (tilts ? 0.0f : in.pitch);
    f32 headYaw = std::sin(t * 0.6f) * 0.15f;
    if (in.anim == Anim::Graze)
        headPitch = -0.7f + std::sin(t * 6.0f) * 0.08f;
    else if (in.anim == Anim::Talk)
        headPitch = std::sin(t * 7.0f) * 0.15f;
    else if (in.anim == Anim::Walk || in.anim == Anim::Run)
        headYaw = 0.0f;
    set(Bone::Head, axisAngle(Y, headYaw) * axisAngle(X, headPitch));

    // Tails wag, fins paddle, wings flap.
    const bool swimming = in.anim == Anim::Swim;
    const f32 tailSpeed = swimming ? 12.0f : 5.0f;
    set(Bone::Tail, axisAngle(Y, std::sin(t * tailSpeed) * (swimming ? 0.5f : 0.25f)));
    const f32 fin = std::sin(t * 6.0f) * 0.35f;
    set(Bone::FinLeft, axisAngle(Y, fin));
    set(Bone::FinRight, axisAngle(Y, -fin));
    f32 flap = 0.0f;
    if (in.anim == Anim::Fly)
        flap = std::sin(t * 16.0f) * 0.9f;
    else if (in.anim == Anim::Roost)
        flap = 1.2f; // folded
    set(Bone::WingLeft, axisAngle(Z, -flap));
    set(Bone::WingRight, axisAngle(Z, flap));
    set(Bone::Lure, axisAngle(X, std::sin(t * 2.0f) * 0.2f));

    switch (in.anim) {
    case Anim::Hop: {
        const f32 h = std::abs(std::sin(ph * 0.5f));
        p.bodyOffset.y = h * 0.35f;
        const f32 tuck = -0.6f * h;
        set(Bone::LegBackLeft, axisAngle(X, tuck));
        set(Bone::LegBackRight, axisAngle(X, tuck));
        break;
    }
    case Anim::Hide:
        // Legged creatures (hedgehogs) curl up: lower and a touch shorter,
        // head tucked, never bigger than standing. poseModel puffs legless
        // ones (pufferfish) up instead.
        p.bodyScale = vec3(1.0f, 0.7f, 0.9f);
        set(Bone::Head, axisAngle(X, -0.5f));
        break;
    case Anim::Attack:
        set(Bone::Head, axisAngle(X, -0.3f + std::sin(t * 14.0f) * 0.3f));
        set(Bone::ArmLeft, axisAngle(X, -1.4f + std::sin(t * 14.0f) * 0.5f));
        set(Bone::ArmRight, axisAngle(X, -1.4f - std::sin(t * 14.0f) * 0.5f));
        break;
    case Anim::Dead:
        p.roll = 1.5707964f;
        break;
    case Anim::Sit:
        // Haunches down: back legs fold under, the body tips nose-up, front legs stay straight.
        set(Bone::LegBackLeft, axisAngle(X, 1.25f));
        set(Bone::LegBackRight, axisAngle(X, 1.25f));
        set(Bone::Tail, axisAngle(Y, std::sin(t * 2.0f) * 0.3f));
        p.sitTilt = 0.6f;
        break;
    case Anim::Sleep: // curled on its side, breathing slowly
        p.roll = 1.5707964f;
        p.bodyScale = vec3(1.0f, 1.0f + std::sin(t * 1.3f) * 0.02f, 1.0f);
        set(Bone::Head, axisAngle(X, -0.3f));
        break;
    case Anim::Idle:
        p.bodyOffset.y = std::sin(t * 1.7f) * 0.01f;
        break;
    default:
        break;
    }
    return p;
}

bool hasLegs(const Model& model) {
    for (const ModelPart& part : model.parts)
        if (part.bone >= Bone::LegFrontLeft && part.bone <= Bone::LegBackRight)
            return true;
    return false;
}

} // namespace

void poseModel(const Model& model, const PoseInput& in, std::vector<PosedBox>& out) {
    Pose pose = computePose(in);
    if (in.anim == Anim::Hide && !hasLegs(model)) {
        PoseInput idle = in;
        idle.anim = Anim::Idle;
        pose = computePose(idle);
        pose.bodyScale = vec3(1.35f); // a pufferfish puffs up
    }
    const quat body = glm::angleAxis(in.yaw, vec3(0, 1, 0));
    // Swimmers and fliers tilt their whole body with the climb angle; walkers only move the head.
    const quat tilt = (in.anim == Anim::Swim || in.anim == Anim::Fly) ? glm::angleAxis(in.pitch, vec3(1, 0, 0))
                                                                      : quat(1.0f, 0.0f, 0.0f, 0.0f);
    const quat roll = glm::angleAxis(pose.roll, vec3(0, 0, 1));
    const quat whole = body * tilt * roll;
    const std::array<u32, 3>* palette =
        model.palettes.empty() ? nullptr : &model.palettes[in.variant % model.palettes.size()];
    // Babies: about half size, heads a little bigger for their bodies.
    const f32 grow = glm::clamp(in.growth, 0.0f, 1.0f);
    const f32 size = 0.5f + 0.5f * grow;
    const f32 headBoost = 1.0f + 0.35f * (1.0f - grow);
    const vec3 scale = pose.bodyScale * model.scale * size;
    // Sitting: the body tips nose-up about the front feet, so the haunches
    // come down to the ground (back legs folded under) and the front legs
    // stay planted. The tilt is capped so the hind end never sinks below
    // the ground.
    vec3 sitPivot(0.0f);
    quat sit(1.0f, 0.0f, 0.0f, 0.0f);
    if (pose.sitTilt != 0.0f) {
        f32 legH = 0.0f, front = 1e9f, hind = -1e9f;
        for (const ModelPart& part : model.parts) {
            if (part.bone == Bone::Body)
                hind = std::max(hind, part.max.z); // the rump, not the tail
            if (part.bone == Bone::LegBackLeft || part.bone == Bone::LegBackRight)
                legH = std::max(legH, part.max.y - part.min.y);
            if (part.bone == Bone::LegFrontLeft || part.bone == Bone::LegFrontRight)
                front = std::min(front, (part.min.z + part.max.z) * 0.5f);
        }
        if (front > hind)
            front = 0.0f;
        sitPivot = vec3(0.0f, 0.0f, front);
        const f32 reach = std::max(hind - front, 0.05f);
        sit = glm::angleAxis(std::min(pose.sitTilt, std::atan2(legH, reach)), vec3(1, 0, 0));
    }
    for (const ModelPart& part : model.parts) {
        if (part.fleece && in.sheared)
            continue;
        const quat bq = pose.bone[static_cast<usize>(part.bone)];
        vec3 centre = (part.min + part.max) * 0.5f;
        vec3 half = (part.max - part.min) * 0.5f;
        if (part.bone == Bone::Head && headBoost != 1.0f) {
            centre = part.pivot + (centre - part.pivot) * headBoost;
            half *= headBoost;
        }
        vec3 local = part.pivot + bq * (centre - part.pivot);
        quat r = whole * bq;
        if (pose.sitTilt != 0.0f) {
            local = sitPivot + sit * (local - sitPivot);
            r = whole * sit * bq;
        }
        PosedBox b;
        b.rotation = vec4(r.x, r.y, r.z, r.w);
        b.center = in.position + whole * ((local + pose.bodyOffset) * scale);
        b.halfExtents = half * scale;
        u32 color = part.color;
        if (part.paletteSlot > 0 && palette)
            color = (*palette)[(part.paletteSlot - 1) % 3];
        b.color = tint(color, in.hurt);
        b.emissive = part.emissive;
        out.push_back(b);
    }
}

} // namespace dc::creatures
