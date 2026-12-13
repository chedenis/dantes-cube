#include "dc/client/camera.hpp"
#include "debug_lines.hpp"
#include "input_router.hpp"

#include <benchmark/benchmark.h>
#include <vector>

using namespace dc;
using namespace dc::platform::detail;

// One frame of input for 4 split-screen players: a typical event burst
// (mouse motion, a key, stick motion on three pads) plus building 4 snapshots.
static void BM_InputRouterFrame4Players(benchmark::State& state) {
    InputRouter r;
    r.key(hid::W, true);
    for (GamepadId id = 1; id <= 3; ++id)
        r.gamepadAdded(id);
    f32 v = 0.0f;
    for (auto _ : state) {
        r.beginFrame();
        r.mouseMotion(3.0f, -1.0f);
        r.mouseMotion(2.0f, 0.5f);
        v = v > 0.9f ? -0.9f : v + 0.01f;
        for (GamepadId id = 1; id <= 3; ++id) {
            r.gamepadAxis(id, PadAxis::LeftX, v);
            r.gamepadAxis(id, PadAxis::RightY, -v);
            r.gamepadAxis(id, PadAxis::RightTrigger, v);
        }
        r.key(hid::Space, v > 0.0f);
        r.endFrame(1.0f / 60.0f);
        benchmark::DoNotOptimize(r.snapshots().data());
    }
}
BENCHMARK(BM_InputRouterFrame4Players);

// The camera sandbox's per-view cost: clip and project a 129x129-line grid.
static void BM_ProjectDebugGrid(benchmark::State& state) {
    std::vector<sandbox::DebugLine> grid;
    sandbox::appendGrid(grid, 64, 1, 0.0f);
    client::FirstPersonCamera cam;
    cam.position = {0.0f, 3.0f, 10.0f};
    cam.pitch = -0.35f;
    const mat4 vp = cam.projectionMatrix(16.0f / 9.0f) * cam.viewMatrix();
    std::vector<sandbox::ScreenLine> out;
    out.reserve(grid.size());
    for (auto _ : state) {
        sandbox::projectLines(vp, grid, {1280.0f, 720.0f}, out);
        benchmark::DoNotOptimize(out.data());
    }
    state.SetItemsProcessed(state.iterations() * static_cast<i64>(grid.size()));
}
BENCHMARK(BM_ProjectDebugGrid);
