#include <gtest/gtest.h>

#include "dc/platform/window.hpp"
#include "dc/render/renderer.hpp"
#include "dc/render/view.hpp"

using namespace dc;
using namespace dc::render;

TEST(SplitScreen, LayoutsCoverTheScreen) {
    for (u32 n = 1; n <= 4; ++n) {
        const auto vps = splitScreenLayout(n);
        ASSERT_EQ(vps.size(), n);
        f32 area = 0.0f;
        for (const Viewport& v : vps)
            area += v.width * v.height;
        EXPECT_FLOAT_EQ(area, 1.0f) << n << " players";
    }
}

TEST(NullRenderer, AcceptsCalls) {
    auto window = platform::Window::create({});
    ASSERT_TRUE(window);
    auto r = Renderer::create(*window);
    ASSERT_TRUE(r);
    meshing::MeshData m;
    m.vertices.resize(4);
    m.faceQuadCounts[0] = 1;
    r->upload(world::ChunkCoord(0, 0, 0), m);
    EXPECT_EQ(r->stats().chunksResident, 1u);
    r->remove(world::ChunkCoord(0, 0, 0));
    EXPECT_EQ(r->stats().chunksResident, 0u);
    View v;
    r->render(std::span(&v, 1));
}
