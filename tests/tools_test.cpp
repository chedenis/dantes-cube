#include <gtest/gtest.h>

#include <algorithm>

#include "dc/tools/debug_ui.hpp"

using namespace dc::tools;

TEST(DebugUi, RegisterAndUnregisterPanels) {
    const PanelId id = registerPanel("Test panel", [] {});
    auto names = panelNames();
    EXPECT_NE(std::find(names.begin(), names.end(), "Test panel"), names.end());
    unregisterPanel(id);
    names = panelNames();
    EXPECT_EQ(std::find(names.begin(), names.end(), "Test panel"), names.end());
    drawOverlay();
}

TEST(DebugUi, FrameStatsRoundTrip) {
    FrameStats s;
    s.frameMs = 6.9f;
    publishFrameStats(s);
    EXPECT_FLOAT_EQ(latestFrameStats().frameMs, 6.9f);
}

TEST(DebugUi, OverlayDrawsOnlyVisiblePanels) {
    int shown = 0, hidden = 0;
    const PanelId a = registerPanel("Shown panel", [&] { ++shown; }, true);
    const PanelId b = registerPanel("Hidden panel", [&] { ++hidden; });

    setOverlayVisible(false);
    drawOverlay();
    EXPECT_EQ(shown, 0) << "a hidden overlay draws nothing";

    setOverlayVisible(true);
    drawOverlay();
    drawOverlay();
#if DC_WITH_IMGUI
    EXPECT_EQ(shown, 2);
    EXPECT_EQ(hidden, 0);
    setPanelVisible(b, true);
    setPanelVisible(a, false);
    drawOverlay();
    EXPECT_EQ(shown, 2);
    EXPECT_EQ(hidden, 1);
    // Built-in panels appear once the overlay has run.
    auto names = panelNames();
    for (const char* builtin : {"Frame stats", "Network", "Profiler"})
        EXPECT_NE(std::find(names.begin(), names.end(), builtin), names.end()) << builtin;
#else
    EXPECT_EQ(shown, 0);
#endif
    setOverlayVisible(false);
    unregisterPanel(a);
    unregisterPanel(b);
}

TEST(DebugUi, PanelMayRegisterAnotherPanelWhileDrawing) {
    PanelId child = 0;
    const PanelId parent = registerPanel("Parent", [&] {
        if (child == 0)
            child = registerPanel("Child", [] {}, true);
    }, true);
    setOverlayVisible(true);
    drawOverlay();
    drawOverlay();
    setOverlayVisible(false);
#if DC_WITH_IMGUI
    EXPECT_NE(child, 0u);
#endif
    unregisterPanel(parent);
    if (child)
        unregisterPanel(child);
}
