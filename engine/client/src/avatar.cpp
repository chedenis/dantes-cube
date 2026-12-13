#include "avatar.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/quaternion.hpp>

#include "dc/assets/gltf.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"

namespace dc::client {

render::ModelInstance poseAvatar(render::ModelId model, const AvatarPose& p, f32 height, u32 hiddenInViews) {
    // How much the body is walking: 0 standing, 1 at walk speed, ~1.3 sprinting.
    const f32 gait = p.airborne ? 0.0f : std::clamp(p.horizontalSpeed / 4.3f, 0.0f, 1.4f);
    const f32 run = std::clamp((p.horizontalSpeed - 4.6f) / 1.0f, 0.0f, 1.0f);
    const f32 s = std::sin(p.walkPhase);

    // Waddle: roll towards the stepping foot (pivot at the feet), bob up at
    // mid-stride. Idle: a slow, small sway so a standing player looks alive.
    const f32 roll = 0.11f * gait * s + 0.018f * std::sin(p.time * 1.7f) * (1.0f - std::min(gait, 1.0f));
    const f32 bob = 0.045f * gait * std::abs(std::cos(p.walkPhase)) * (height / 1.8f);
    // Lean forward (top towards -Z) when running, back a touch in the air.
    const f32 lean = -0.12f * run - 0.03f * gait + (p.airborne ? 0.06f : 0.0f) + (p.crouching ? -0.18f : 0.0f);

    const quat q = glm::angleAxis(p.yaw, vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(lean, vec3(1.0f, 0.0f, 0.0f)) *
                   glm::angleAxis(roll, vec3(0.0f, 0.0f, 1.0f));
    render::ModelInstance i;
    i.model = model;
    i.rotation = vec4(q.x, q.y, q.z, q.w);
    i.position = p.feet + vec3(0.0f, bob - (p.crouching ? 0.12f : 0.0f), 0.0f);
    i.scale = 1.0f;
    i.hiddenInViews = hiddenInViews;
    i.hurt = std::clamp(p.hurt, 0.0f, 1.0f);
    i.walkPhase = p.walkPhase;
    i.stepHeight = 0.06f * std::min(gait, 1.2f) * (height / 1.8f);
    return i;
}

bool Avatar::load(render::Renderer& renderer, const std::filesystem::path& path, f32 height, f32 yawDegrees) {
    DC_PROFILE_ZONE();
    assets::LoadError err;
    auto model = assets::loadGltf(path, &err);
    if (!model) {
        DC_LOG_WARN("client: avatar model {} not loaded ({}); players stay box models", path.string(), err.message);
        return false;
    }
    m_height = std::max(height, 0.1f);
    assets::fitToHeight(*model, {m_height, yawDegrees});

    // assets::MeshVertex and render::ModelVertex share one layout.
    static_assert(sizeof(assets::MeshVertex) == sizeof(render::ModelVertex));
    render::ModelMesh mesh;
    mesh.vertices = std::span(reinterpret_cast<const render::ModelVertex*>(model->vertices.data()),
                              model->vertices.size());
    mesh.indices = model->indices;
    mesh.encodedImage = model->baseColorImage;
    mesh.doubleSided = model->doubleSided;
    mesh.footHeight = m_height * kAvatarFootFraction;
    m_model = renderer.addModel(mesh);
    if (m_model == render::kNoModel) {
        DC_LOG_WARN("client: renderer refused the avatar model {}", path.string());
        return false;
    }
    DC_LOG_INFO("client: avatar {} ({} triangles{})", path.filename().string(), model->indices.size() / 3,
                model->generator.empty() ? "" : ", from " + model->generator);
    return true;
}

} // namespace dc::client
