#pragma once
// One camera view to draw (frozen). Split screen passes one View per local
// player; all views share the same chunk meshes on the GPU.

#include <string>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::render {

// Normalised viewport: (0,0) top-left, (1,1) bottom-right of the swapchain image.
struct Viewport {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 width = 1.0f;
    f32 height = 1.0f;
};

struct View {
    vec3 position{0.0f};       // camera position in world space (metres)
    mat4 viewMatrix{1.0f};     // world -> view
    mat4 projMatrix{1.0f};     // Vulkan clip space: depth 0..1, Y down handled by the renderer (reverse-Z allowed)
    Viewport viewport;
    f32 viewDistance = 512.0f; // metres; chunks beyond are culled
    // Medium fog (camera under water or in lava): when fogDistance > 0 the view
    // sky turns fogColor and everything fades to it, fully at fogDistance metres.
    vec3 fogColor{0.0f};       // linear RGB
    f32 fogDistance = 0.0f;
    // Night vision (status effect), 0..1: lifts the dark so caves and night
    // read as if lit (fades in and out at the effect's ends).
    f32 nightVision = 0.0f;
    // Day and night (dc/world/day_cycle.hpp): 0 sunrise, 0.25 noon, 0.5
    // sunset, 0.75 midnight. Negative = no cycle (the fixed afternoon). Sets
    // the surface sky colour and how much daylight lights the blocks; deep
    // underground the depth bands win, so caves look the same day and night.
    f32 timeOfDay = -1.0f;
    bool drawCrosshair = true;
    // Optional highlighted voxel (crosshair target).
    bool hasHighlight = false;
    ivec3 highlightVoxel{0};
    // Heads-up text drawn in the view's top-left corner ('\n' starts a new
    // line): coordinates, facing, what is underfoot. Printable ASCII; other
    // bytes draw as '?'. Empty = no text. Sized to the viewport's height.
    std::string hudText;
};

// Standard split-screen layouts for 1-4 players (frozen so UI and input agree):
// 1: full screen; 2: top/bottom; 3: top full width + two bottom halves; 4: 2x2 grid.
std::vector<Viewport> splitScreenLayout(u32 playerCount);

} // namespace dc::render
