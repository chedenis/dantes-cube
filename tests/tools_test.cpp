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
