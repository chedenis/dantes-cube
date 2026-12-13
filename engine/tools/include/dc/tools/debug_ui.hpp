#pragma once
// Debug overlay registry (frozen interface). Any module or app registers a
// named panel; the overlay (Dear ImGui, WS6) draws every visible panel each
// frame. Panel callbacks call ImGui directly and only run when DC_WITH_IMGUI
// is on, so wrap ImGui calls in `#if DC_WITH_IMGUI`.
//
//     dc::tools::registerPanel("World gen", [&] { ImGui::SliderInt(...); });

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::tools {

using PanelFn = std::function<void()>;
using PanelId = u32;

PanelId registerPanel(std::string_view name, PanelFn draw, bool visibleByDefault = false);
void unregisterPanel(PanelId id);

void setOverlayVisible(bool visible);
bool overlayVisible();
void setPanelVisible(PanelId id, bool visible);

std::vector<std::string> panelNames();

// Called once per frame by the client, between the renderer's begin and end of the UI pass.
void drawOverlay();

// Common numbers the HUD/net panels show; filled by client and server.
struct FrameStats {
    f32 frameMs = 0.0f;
    f32 simTickMs = 0.0f;
    u32 chunksLoaded = 0;
    u32 chunksMeshQueued = 0;
    f32 rttMs = 0.0f;
    f32 packetLossPercent = 0.0f;
    u64 bytesInPerSecond = 0;
    u64 bytesOutPerSecond = 0;
};
void publishFrameStats(const FrameStats& stats);
FrameStats latestFrameStats();

} // namespace dc::tools
