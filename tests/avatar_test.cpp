// Avatar posing (client): the instance transform that makes a static model
// walk: facing, waddle, steps, hide masks.

#include <gtest/gtest.h>

#include <cmath>

#include <glm/gtc/quaternion.hpp>

#include "avatar.hpp"

using namespace dc;
using namespace dc::client;

namespace {
vec3 rotate(const render::ModelInstance& i, vec3 v) {
    const glm::quat q(i.rotation.w, i.rotation.x, i.rotation.y, i.rotation.z);
    return q * v;
}
} // namespace

TEST(Avatar, StandingFacesTheLookYawAndKeepsFeetStill) {
    AvatarPose p;
    p.feet = vec3(3, 10, -2);
    p.yaw = 1.0f;
    const render::ModelInstance i = poseAvatar(7, p, 1.8f, 0b10u);
    EXPECT_EQ(i.model, 7u);
    EXPECT_EQ(i.hiddenInViews, 0b10u);
    EXPECT_EQ(i.stepHeight, 0.0f);
    EXPECT_NEAR(glm::distance(i.position, p.feet), 0.0f, 1e-5f);
    // Model forward (-Z) turns like the camera: yaw 1 rad to the left.
    const vec3 fwd = rotate(i, vec3(0, 0, -1));
    EXPECT_NEAR(fwd.x, -std::sin(1.0f), 0.03f);
    EXPECT_NEAR(fwd.z, -std::cos(1.0f), 0.03f);
    EXPECT_GT(rotate(i, vec3(0, 1, 0)).y, 0.999f) << "standing upright, only a slight idle sway";
}

TEST(Avatar, WalkingWaddlesSideToSideAndSteps) {
    AvatarPose p;
    p.horizontalSpeed = 4.3f;
    p.walkPhase = 3.14159f / 2.0f;
    const render::ModelInstance a = poseAvatar(1, p, 1.8f, 0);
    p.walkPhase = 3.0f * 3.14159f / 2.0f;
    const render::ModelInstance b = poseAvatar(1, p, 1.8f, 0);
    EXPECT_GT(a.stepHeight, 0.03f);
    const f32 rollA = rotate(a, vec3(0, 1, 0)).x, rollB = rotate(b, vec3(0, 1, 0)).x;
    EXPECT_GT(std::abs(rollA), 0.05f);
    EXPECT_LT(rollA * rollB, 0.0f) << "leans onto alternate feet";
    EXPECT_EQ(a.walkPhase, 3.14159f / 2.0f);
}

TEST(Avatar, SprintingLeansForwardAndAirborneStopsStepping) {
    AvatarPose p;
    p.horizontalSpeed = 5.6f;
    const render::ModelInstance run = poseAvatar(1, p, 1.8f, 0);
    EXPECT_LT(rotate(run, vec3(0, 1, 0)).z, -0.1f) << "head ahead of the feet (forward is -Z)";
    p.airborne = true;
    EXPECT_EQ(poseAvatar(1, p, 1.8f, 0).stepHeight, 0.0f);
    p.airborne = false;
    p.hurt = 2.0f;
    EXPECT_EQ(poseAvatar(1, p, 1.8f, 0).hurt, 1.0f);
}
