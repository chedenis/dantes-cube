// WS0: panel registry works; drawOverlay() draws nothing until WS6 adds ImGui.

#include "dc/tools/debug_ui.hpp"

#include <algorithm>
#include <mutex>

namespace dc::tools {
namespace {

struct Panel {
    PanelId id;
    std::string name;
    PanelFn draw;
    bool visible;
};

std::mutex g_mutex;
std::vector<Panel> g_panels;
PanelId g_nextId = 1;
bool g_overlayVisible = false;
FrameStats g_stats;

} // namespace

PanelId registerPanel(std::string_view name, PanelFn draw, bool visibleByDefault) {
    std::lock_guard lock(g_mutex);
    const PanelId id = g_nextId++;
    g_panels.push_back({id, std::string(name), std::move(draw), visibleByDefault});
    return id;
}

void unregisterPanel(PanelId id) {
    std::lock_guard lock(g_mutex);
    std::erase_if(g_panels, [&](const Panel& p) { return p.id == id; });
}

void setOverlayVisible(bool v) { g_overlayVisible = v; }
bool overlayVisible() { return g_overlayVisible; }

void setPanelVisible(PanelId id, bool v) {
    std::lock_guard lock(g_mutex);
    for (Panel& p : g_panels)
        if (p.id == id)
            p.visible = v;
}

std::vector<std::string> panelNames() {
    std::lock_guard lock(g_mutex);
    std::vector<std::string> names;
    for (const Panel& p : g_panels)
        names.push_back(p.name);
    return names;
}

void drawOverlay() {
#if DC_WITH_IMGUI
    // TODO(WS6): ImGui::Begin per visible panel, call draw, ImGui::End.
#endif
}

void publishFrameStats(const FrameStats& s) {
    std::lock_guard lock(g_mutex);
    g_stats = s;
}

FrameStats latestFrameStats() {
    std::lock_guard lock(g_mutex);
    return g_stats;
}

} // namespace dc::tools
