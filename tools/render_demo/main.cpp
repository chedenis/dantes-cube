// dc_render_demo: draws the hard-coded 10,000-chunk test world with the Vulkan
// renderer, offscreen, and writes a PNG. Works without a window or GPU driver
// beyond a Vulkan 1.3 ICD (lavapipe is enough for CI).
//
//   dc_render_demo [--out shot.png] [--size 1280x720] [--views 1..4] [--frames N]
//                  [--camera overview|ground|cave|deep] [--no-occlusion] [--bounds] [--validation]
//   dc_render_demo --scene depths [--site surface|shallows|stone|deep|hell|all] [--textures dir]
//
// --scene depths draws the voxel-lit depth showcase (lit_scene.hpp): one site
// per depth band, each lit by the real light propagation. --site all writes
// one PNG per site (<out>-<site>.png).

#include <charconv>
#include <cstdlib>
#include <string>
#include <string_view>

#include "dc/core/log.hpp"
#include "dc/core/time.hpp"
#include "dc/world/block.hpp"
#include "render_internal.hpp"
#include "lit_scene.hpp"
#include "test_scene.hpp"

using namespace dc;
using namespace dc::render;

namespace {

struct Args {
    std::string out = "render_demo.png";
    u32 width = 1280, height = 720;
    u32 views = 1;
    u32 frames = 3;
    std::string camera = "overview";
    bool occlusion = true;
    bool bounds = false;
    bool validation = false;
    std::string scene = "test";
    std::string site = "all";
    std::string textures = DC_SOURCE_BLOCK_TEXTURES;
};

bool parseU32(std::string_view s, u32& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view k = argv[i];
        auto next = [&]() -> std::string_view { return i + 1 < argc ? std::string_view(argv[++i]) : ""; };
        if (k == "--out") {
            a.out = std::string(next());
        } else if (k == "--size") {
            const std::string_view v = next();
            const usize x = v.find('x');
            if (x == std::string_view::npos || !parseU32(v.substr(0, x), a.width) || !parseU32(v.substr(x + 1), a.height))
                return false;
        } else if (k == "--views") {
            if (!parseU32(next(), a.views) || a.views < 1 || a.views > 4)
                return false;
        } else if (k == "--frames") {
            if (!parseU32(next(), a.frames) || a.frames < 1)
                return false;
        } else if (k == "--camera") {
            a.camera = std::string(next());
        } else if (k == "--no-occlusion") {
            a.occlusion = false;
        } else if (k == "--bounds") {
            a.bounds = true;
        } else if (k == "--scene") {
            a.scene = std::string(next());
        } else if (k == "--site") {
            a.site = std::string(next());
        } else if (k == "--textures") {
            a.textures = std::string(next());
        } else if (k == "--validation") {
            a.validation = true;
        } else {
            DC_LOG_ERROR("unknown or invalid argument '{}'", k);
            return false;
        }
    }
    return true;
}

View cameraView(std::string_view name, const Viewport& vp, uvec2 size) {
    if (name == "ground") {
        const f32 h = static_cast<f32>(testSceneHeight(40, 20));
        return makeLookAtView({40.5f, h + 1.7f, 20.5f}, {140.0f, h - 4.0f, -60.0f}, vp, size);
    }
    if (name == "cave") {
        const vec3 eye = testSceneCaveCenter(world::ChunkCoord(1, -2, 0));
        return makeLookAtView(eye, eye + vec3(10.0f, -0.5f, 8.0f), vp, size);
    }
    if (name == "deep") {
        const vec3 eye = testSceneCaveCenter(world::ChunkCoord(-3, -14, 2));
        return makeLookAtView(eye, eye + vec3(9.0f, -1.0f, 6.0f), vp, size);
    }
    return makeLookAtView({-60.0f, 110.0f, 260.0f}, {40.0f, 0.0f, 0.0f}, vp, size);
}

bool savePng(RendererInternal& r, const std::string& path) {
    std::vector<u8> pixels;
    uvec2 size;
    if (!r.readback(pixels, size) || !writePng(path, size.x, size.y, pixels)) {
        DC_LOG_ERROR("could not write {}", path);
        return false;
    }
    DC_LOG_INFO("wrote {}", path);
    return true;
}

int runDepths(RendererInternal& r, const Args& args) {
    world::BlockRegistry blocks;
    const LitSceneBlocks lb = registerLitSceneBlocks(blocks);
    if (!r.loadBlockTextures(blocks.textureNames(), args.textures))
        DC_LOG_WARN("block textures unavailable in {}", args.textures);
    Stopwatch sw;
    const LitScene scene = buildLitScene(blocks, lb);
    DC_LOG_INFO("depth showcase: {} chunks, {} quads, generated + lit + meshed in {:.0f} ms", scene.chunks.size(),
                scene.quads, sw.elapsedSeconds() * 1000.0);
    for (const meshing::MeshData& m : scene.chunks)
        r.upload(m.coord, m);

    std::string stem = args.out;
    if (stem.size() > 4 && stem.ends_with(".png"))
        stem.resize(stem.size() - 4);
    bool ok = true;
    for (const LitSite& site : scene.sites) {
        if (args.site != "all" && args.site != site.name)
            continue;
        View v = makeLookAtView(site.eye, site.target, {}, {args.width, args.height}, 256.0f);
        v.drawCrosshair = false;
        for (u32 f = 0; f < args.frames; ++f)
            r.render(std::span(&v, 1));
        r.waitIdle();
        const Atmosphere a = sampleAtmosphere(defaultDepthBands(), site.eye.y);
        DC_LOG_INFO("{} at y {:.0f}: band '{}', daylight {:.2f}", site.name, site.eye.y, a.name, a.daylight);
        ok &= savePng(r, args.site == "all" ? stem + "-" + std::string(site.name) + ".png" : args.out);
    }
    if (r.validationMessageCount() > 0) {
        DC_LOG_ERROR("{} Vulkan validation messages", r.validationMessageCount());
        return EXIT_FAILURE;
    }
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

} // namespace

int main(int argc, char** argv) {
    Args args;
    if (!parse(argc, argv, args))
        return EXIT_FAILURE;

    OffscreenDesc desc;
    desc.width = args.width;
    desc.height = args.height;
    desc.renderer.validation = args.validation;
    desc.renderer.maxChunks = 16384;
    desc.renderer.meshArenaBytes = 128ull << 20;
    auto r = createOffscreenRenderer(desc);
    if (!r) {
        DC_LOG_ERROR("no Vulkan 1.3 device (or built without DC_WITH_VULKAN)");
        return EXIT_FAILURE;
    }
    r->setOcclusionCulling(args.occlusion);
    r->setDebugChunkBounds(args.bounds);
    if (args.scene == "depths")
        return runDepths(*r, args);

    // Block textures: the core registry's names, generated as PNGs and loaded back.
    world::BlockRegistry blocks;
    world::registerCoreBlocks(blocks);
    const auto names = blocks.textureNames();
    const auto texDir = std::filesystem::temp_directory_path() / "dc_render_demo_textures";
    if (!writeTestTextures(texDir, names) || !r->loadBlockTextures(names, texDir))
        DC_LOG_WARN("block textures unavailable; using the missing-texture pattern");
    auto layer = [&](std::string_view n) {
        for (usize i = 0; i < names.size(); ++i)
            if (names[i] == n)
                return static_cast<world::TextureId>(i);
        return world::TextureId{0};
    };

    TestSceneDesc sd;
    sd.textures = {layer("grass_top"), layer("grass_side"), layer("dirt"), layer("stone"), layer("hellrock"),
                   layer("sand")};
    Stopwatch sw;
    const TestScene scene = buildTestScene(sd);
    DC_LOG_INFO("test scene: {} chunks, {} quads, built in {:.1f} ms", scene.chunks.size(), scene.quads,
                sw.elapsedSeconds() * 1000.0);
    sw.reset();
    for (const meshing::MeshData& m : scene.chunks)
        r->upload(m.coord, m);
    DC_LOG_INFO("uploaded in {:.1f} ms", sw.elapsedSeconds() * 1000.0);

    const auto layout = splitScreenLayout(args.views);
    const char* cams[4] = {args.camera.c_str(), "cave", "ground", "deep"};
    std::vector<View> views;
    for (u32 i = 0; i < args.views; ++i) {
        View v = cameraView(cams[i], layout[i], {args.width, args.height});
        if (args.views > 1)
            v.viewDistance = 320.0f; // split screen: 10 chunks
        v.hasHighlight = i == 0;
        v.highlightVoxel = ivec3(0, testSceneHeight(0, 0) - 1, 0);
        views.push_back(v);
    }

    for (u32 f = 0; f < args.frames; ++f)
        r->render(views);
    r->waitIdle();

    const RenderStats s = r->stats();
    const CullStats cs = r->cullStats();
    DC_LOG_INFO("resident {} chunks, arena {:.1f} MiB, drawn {} chunks / {} quads, GPU {:.2f} ms, CPU {:.2f} ms",
                s.chunksResident, static_cast<f64>(s.meshArenaUsed) / (1024.0 * 1024.0), s.chunksDrawn, s.quadsDrawn,
                s.gpuFrameMs, s.cpuFrameMs);
    for (u32 v = 0; v < cs.viewCount; ++v) {
        const ViewCullStats& c = cs.views[v];
        DC_LOG_INFO("view {} ({}): in frustum {}, drawn early {}, late {}, occluded {}, quads {}", v, cams[v],
                    c.frustumPassed, c.drawnEarly, c.drawnLate, c.occluded, c.quads);
    }

    std::vector<u8> pixels;
    uvec2 size;
    if (!r->readback(pixels, size) || !writePng(args.out, size.x, size.y, pixels)) {
        DC_LOG_ERROR("could not write {}", args.out);
        return EXIT_FAILURE;
    }
    DC_LOG_INFO("wrote {}", args.out);
    if (r->validationMessageCount() > 0) {
        DC_LOG_ERROR("{} Vulkan validation messages", r->validationMessageCount());
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
