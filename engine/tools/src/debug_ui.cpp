// Debug overlay (WS6). Panels are registered by name from any module; when the
// overlay is visible, drawOverlay() builds one ImGui frame: a menu bar that
// toggles each panel, then one window per visible panel.
//
// drawOverlay() owns ImGui::NewFrame()/Render(). Until the SDL3 and Vulkan
// backends are wired in (WS4/WS1), the frame is built headless at a fixed
// display size and ImGui::GetDrawData() is simply not submitted to the GPU.

#include "dc/tools/debug_ui.hpp"

#include <algorithm>
#include <array>
#include <mutex>

#include "dc/core/profile.hpp"
#include "dc/core/time.hpp"

#if DC_WITH_IMGUI
#include <imgui.h>
#endif

namespace dc::tools {
namespace {

struct Panel {
    PanelId id;
    std::string name;
    PanelFn draw;
    bool visible;
};

// Recursive so a panel's draw callback may register or toggle panels.
std::recursive_mutex g_panelMutex;
std::vector<Panel> g_panels;
PanelId g_nextId = 1;
bool g_overlayVisible = false;

std::mutex g_statsMutex;
FrameStats g_stats;

constexpr usize kHistory = 240;
std::array<f32, kHistory> g_frameMsHistory{};
usize g_historyHead = 0;

#if DC_WITH_IMGUI
bool g_builtinsRegistered = false;

void drawFrameStatsPanel() {
    FrameStats s;
    std::array<f32, kHistory> history;
    usize head = 0;
    {
        std::lock_guard lock(g_statsMutex);
        s = g_stats;
        history = g_frameMsHistory;
        head = g_historyHead;
    }
    ImGui::Text("Frame    %.2f ms (%.0f fps)", static_cast<double>(s.frameMs),
                s.frameMs > 0.0f ? 1000.0 / static_cast<double>(s.frameMs) : 0.0);
    ImGui::Text("Sim tick %.2f ms", static_cast<double>(s.simTickMs));
    ImGui::PlotLines("##frame", history.data(), static_cast<int>(kHistory), static_cast<int>(head),
                     "frame ms", 0.0f, 33.3f, ImVec2(0, 60));
    ImGui::Separator();
    ImGui::Text("Chunks loaded %u, mesh queue %u", s.chunksLoaded, s.chunksMeshQueued);
}

void drawNetworkPanel() {
    const FrameStats s = latestFrameStats();
    ImGui::Text("RTT       %.1f ms", static_cast<double>(s.rttMs));
    ImGui::Text("Loss      %.1f %%", static_cast<double>(s.packetLossPercent));
    ImGui::Text("In        %.1f KiB/s", static_cast<double>(s.bytesInPerSecond) / 1024.0);
    ImGui::Text("Out       %.1f KiB/s", static_cast<double>(s.bytesOutPerSecond) / 1024.0);
}

void drawProfilerPanel() {
#if defined(DC_WITH_TRACY)
    ImGui::TextUnformatted("Tracy client: built in (on demand)");
    ImGui::Text("Profiler GUI connected: %s", TracyIsConnected ? "yes" : "no");
#else
    ImGui::TextUnformatted("Tracy client: not built (DC_WITH_TRACY=OFF)");
#endif
}

void ensureContext() {
    if (ImGui::GetCurrentContext())
        return;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // no imgui.ini next to the executable
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    // Headless until a renderer backend owns the font texture.
    unsigned char* pixels = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
}

void registerBuiltins() {
    if (g_builtinsRegistered)
        return;
    g_builtinsRegistered = true;
    registerPanel("Frame stats", &drawFrameStatsPanel, true);
    registerPanel("Network", &drawNetworkPanel);
    registerPanel("Profiler", &drawProfilerPanel);
}
#endif

} // namespace

PanelId registerPanel(std::string_view name, PanelFn draw, bool visibleByDefault) {
    std::lock_guard lock(g_panelMutex);
    const PanelId id = g_nextId++;
    g_panels.push_back({id, std::string(name), std::move(draw), visibleByDefault});
    return id;
}

void unregisterPanel(PanelId id) {
    std::lock_guard lock(g_panelMutex);
    std::erase_if(g_panels, [&](const Panel& p) { return p.id == id; });
}

void setOverlayVisible(bool v) {
    std::lock_guard lock(g_panelMutex);
    g_overlayVisible = v;
}

bool overlayVisible() {
    std::lock_guard lock(g_panelMutex);
    return g_overlayVisible;
}

void setPanelVisible(PanelId id, bool v) {
    std::lock_guard lock(g_panelMutex);
    for (Panel& p : g_panels)
        if (p.id == id)
            p.visible = v;
}

std::vector<std::string> panelNames() {
    std::lock_guard lock(g_panelMutex);
    std::vector<std::string> names;
    names.reserve(g_panels.size());
    for (const Panel& p : g_panels)
        names.push_back(p.name);
    return names;
}

void drawOverlay() {
#if DC_WITH_IMGUI
    DC_PROFILE_ZONE();
    std::lock_guard lock(g_panelMutex);
    registerBuiltins();
    if (!g_overlayVisible)
        return;

    ensureContext();
    static Stopwatch frameClock;
    ImGuiIO& io = ImGui::GetIO();
    io.DeltaTime = std::max(static_cast<f32>(frameClock.elapsedSeconds()), 1e-4f);
    frameClock.reset();

    ImGui::NewFrame();
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("Panels")) {
            for (Panel& p : g_panels)
                ImGui::MenuItem(p.name.c_str(), nullptr, &p.visible);
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }
    // Index loop: a callback may register panels (push_back) while we iterate.
    for (usize i = 0; i < g_panels.size(); ++i) {
        if (!g_panels[i].visible || !g_panels[i].draw)
            continue;
        // "##id" keeps two panels with the same title from sharing one window.
        const std::string title = g_panels[i].name + "##" + std::to_string(g_panels[i].id);
        bool open = true;
        if (ImGui::Begin(title.c_str(), &open))
            g_panels[i].draw();
        ImGui::End();
        if (i < g_panels.size() && !open)
            g_panels[i].visible = false;
    }
    ImGui::Render(); // renderer backend (WS1) submits ImGui::GetDrawData()
#endif
}

void publishFrameStats(const FrameStats& s) {
    std::lock_guard lock(g_statsMutex);
    g_stats = s;
    g_frameMsHistory[g_historyHead] = s.frameMs;
    g_historyHead = (g_historyHead + 1) % kHistory;
}

FrameStats latestFrameStats() {
    std::lock_guard lock(g_statsMutex);
    return g_stats;
}

} // namespace dc::tools
