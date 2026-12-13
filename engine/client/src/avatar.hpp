#pragma once
// Player avatars: the glTF model from ClientConfig::avatarModel, loaded once,
// uploaded to the renderer and posed per player per frame. The model is a
// static mesh, so the life comes from the pose: a side-to-side waddle and bob
// while walking, a forward lean when running, feet that step (in the model
// shader), a slow idle sway and the red hurt flash.

#include <filesystem>

#include "dc/core/types.hpp"
#include "dc/render/model.hpp"
#include "dc/render/renderer.hpp"

namespace dc::client {

struct AvatarPose {
    vec3 feet{0.0f};
    f32 yaw = 0.0f;           // radians, the player's look yaw
    f32 horizontalSpeed = 0;  // m/s
    f32 walkPhase = 0.0f;     // radians, ~7 per metre walked
    f32 hurt = 0.0f;          // 0..1
    f32 time = 0.0f;          // seconds, for the idle sway
    bool airborne = false;
    bool crouching = false;
};

// Fraction of the model's height that counts as feet (the foot-step band).
inline constexpr f32 kAvatarFootFraction = 0.068f;

// Pure: the instance for one player. hiddenInViews hides it in those views.
render::ModelInstance poseAvatar(render::ModelId model, const AvatarPose& pose, f32 height, u32 hiddenInViews);

class Avatar {
public:
    // Loads, fits and uploads the model. Returns false (and logs) when the
    // file is missing or broken; players then stay box models.
    bool load(render::Renderer& renderer, const std::filesystem::path& path, f32 height, f32 yawDegrees);
    bool loaded() const { return m_model != render::kNoModel; }
    render::ModelId model() const { return m_model; }
    f32 height() const { return m_height; }

private:
    render::ModelId m_model = render::kNoModel;
    f32 m_height = 1.8f;
};

} // namespace dc::client
