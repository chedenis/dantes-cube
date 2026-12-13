// Camera sandbox (WS4): flies 1-4 split-screen debug cameras over a grid of
// lines, drawn with SDL's 2D renderer, to check windowing, input mapping,
// the first-person camera and the crosshair pick ray before the Vulkan
// renderer exists.
//
//   dc_camera_sandbox [--players N] [--frames N] [--autopilot]
//                     [--screenshot-dir DIR] [--screenshot-every N]
//
// Click to capture the mouse, Esc to release it. WASD / left stick move,
// mouse / right stick look, Space / A rise, Shift / B sink, Ctrl / left stick
// click sprint. Each gamepad joins as the next player.

#include "dc/core/log.hpp"
#include "dc/core/time.hpp"
#include "dc/platform/window.hpp"
#include "dc/render/view.hpp"
#include "debug_lines.hpp"
#include "fly_camera.hpp"

#include <SDL3/SDL.h>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace dc;

struct Args {
    u32 players = 1;
    u64 frames = 0; // 0 = until the window closes
    bool autopilot = false;
    std::string screenshotDir;
    u64 screenshotEvery = 0;
};

bool parseU64(std::string_view s, u64& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

bool parseArgs(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view k = argv[i];
        auto next = [&]() -> std::string_view { return i + 1 < argc ? std::string_view(argv[++i]) : ""; };
        u64 v = 0;
        if (k == "--players" && parseU64(next(), v) && v >= 1 && v <= platform::kMaxLocalPlayers)
            a.players = static_cast<u32>(v);
        else if (k == "--frames" && parseU64(next(), v))
            a.frames = v;
        else if (k == "--autopilot")
            a.autopilot = true;
        else if (k == "--screenshot-dir")
            a.screenshotDir = std::string(next());
        else if (k == "--screenshot-every" && parseU64(next(), v))
            a.screenshotEvery = v;
        else {
            DC_LOG_ERROR("unknown or invalid argument '{}'", k);
            return false;
        }
    }
    return true;
}

// Scripted input so the sandbox can be recorded without a person: each player
// cruises forward at about 3 m altitude while turning and nodding, at its own rate.
platform::InputSnapshot autopilotInput(u32 player, f64 t, f32 dt, const client::FirstPersonCamera& cam) {
    platform::InputSnapshot s;
    s.connected = true;
    s.device = platform::DeviceKind::Gamepad;
    const f32 phase = static_cast<f32>(player) * 1.7f;
    const f32 tf = static_cast<f32>(t);
    const f32 targetPitch = -0.45f + 0.2f * glm::sin(tf * 0.9f + phase);
    s.move = {0.35f * glm::sin(tf * 0.7f + phase), 0.8f};
    s.look = {(0.35f + 0.1f * static_cast<f32>(player)) * dt, (targetPitch - cam.pitch) * 3.0f * dt};
    if (cam.position.y < 2.5f)
        s.down.set(static_cast<usize>(platform::Action::Jump));
    else if (cam.position.y > 3.5f)
        s.down.set(static_cast<usize>(platform::Action::Crouch));
    return s;
}

// Where the crosshair ray meets the ground plane y = 0, as the voxel just
// below it. Stand-in for dc::world::raycastVoxels (WS2) over a flat world.
std::optional<ivec3> pickGroundVoxel(const world::Ray& ray, f32 maxDistance) {
    const vec3 d = glm::normalize(ray.direction);
    if (d.y >= -1e-4f || ray.origin.y <= 0.0f)
        return std::nullopt;
    const f32 t = -ray.origin.y / d.y;
    if (t > maxDistance)
        return std::nullopt;
    const vec3 hit = ray.origin + d * t;
    return ivec3(static_cast<i32>(glm::floor(hit.x)), -1, static_cast<i32>(glm::floor(hit.z)));
}

void setColor(SDL_Renderer* r, u32 rgba) {
    SDL_SetRenderDrawColor(r, static_cast<u8>(rgba >> 24), static_cast<u8>(rgba >> 16),
                           static_cast<u8>(rgba >> 8), static_cast<u8>(rgba));
}

const char* deviceName(platform::DeviceKind k) {
    switch (k) {
    case platform::DeviceKind::KeyboardMouse:
        return "keyboard+mouse";
    case platform::DeviceKind::Gamepad:
        return "gamepad";
    default:
        return "no device";
    }
}

constexpr f32 kReach = 32.0f;
constexpr std::array<u32, 4> kPlayerColors{0xffd040ffu, 0x40e0a0ffu, 0xff70d0ffu, 0x70c0ffffu};

} // namespace

int main(int argc, char** argv) {
    Args args;
    if (!parseArgs(argc, argv, args))
        return EXIT_FAILURE;

    platform::WindowDesc desc;
    desc.title = "Dante's Cube - camera sandbox";
    desc.width = 1280;
    desc.height = 720;
    desc.vulkan = false; // drawn with SDL's 2D renderer
    auto window = platform::Window::create(desc);
    if (!window) {
        DC_LOG_ERROR("could not create a window");
        return EXIT_FAILURE;
    }
    if (window->isHeadless()) {
        DC_LOG_WARN("no display: the camera sandbox needs a window, exiting");
        return EXIT_SUCCESS;
    }

    // dc::platform keeps SDL private; the sandbox is a debug tool, so it finds
    // the one SDL window and draws into it with SDL_Renderer.
    int windowCount = 0;
    SDL_Window** windows = SDL_GetWindows(&windowCount);
    SDL_Window* sdlWindow = windows && windowCount > 0 ? windows[0] : nullptr;
    SDL_free(windows);
    SDL_Renderer* renderer = sdlWindow ? SDL_CreateRenderer(sdlWindow, nullptr) : nullptr;
    if (!renderer) {
        DC_LOG_ERROR("SDL_CreateRenderer failed: {}", SDL_GetError());
        return EXIT_FAILURE;
    }
    SDL_SetRenderVSync(renderer, 1);
    DC_LOG_INFO("camera sandbox: {} player(s), SDL renderer '{}'", args.players,
                SDL_GetRendererName(renderer));
    if (!args.screenshotDir.empty())
        std::filesystem::create_directories(args.screenshotDir);

    std::vector<sandbox::DebugLine> world;
    sandbox::appendGrid(world, 64, 1, 0.0f);
    // A few landmarks so motion is easy to read: 1 m wide pillars every 8 m.
    for (i32 x = -32; x <= 32; x += 8)
        for (i32 z = -32; z <= 32; z += 8)
            if ((x / 8 + z / 8) % 2 == 0)
                sandbox::appendBox(world, vec3(x, 0, z), vec3(x + 1, 1 + std::abs(x + z) / 16, z + 1),
                                   0xb06030ffu);

    std::vector<sandbox::DebugFlyCamera> cams(args.players);
    for (u32 i = 0; i < args.players; ++i) {
        cams[i].camera.position = vec3(static_cast<f32>(i) * 3.0f, 3.0f, 10.0f);
        cams[i].camera.pitch = -0.35f;
    }
    // Per player: a box at its head (drawn in the other players' views) and its crosshair target.
    std::vector<std::vector<sandbox::DebugLine>> heads(args.players);
    std::vector<std::vector<sandbox::DebugLine>> targetBoxes(args.players);
    std::vector<std::optional<ivec3>> targets(args.players);
    std::vector<sandbox::ScreenLine> screen;
    screen.reserve(world.size());

    const auto drawLines = [&](const mat4& viewProj, std::span<const sandbox::DebugLine> lines, vec2 size) {
        sandbox::projectLines(viewProj, lines, size, screen);
        for (const sandbox::ScreenLine& l : screen) {
            setColor(renderer, l.rgba);
            SDL_RenderLine(renderer, l.a.x, l.a.y, l.b.x, l.b.y);
        }
    };

    Stopwatch frameTimer;
    const f64 start = nowSeconds();
    for (u64 frame = 0; args.frames == 0 || frame < args.frames; ++frame) {
        const f32 dt = glm::min(static_cast<f32>(frameTimer.elapsedSeconds()), 0.1f);
        frameTimer.reset();

        const platform::FrameEvents ev = window->pollEvents();
        if (ev.quitRequested)
            break;
        const auto inputs = window->inputs();

        // Mouse capture belongs to player 0's keyboard and mouse.
        const platform::InputSnapshot& p0 = inputs[0];
        if (!window->isMouseCaptured() && p0.wasPressed(platform::Action::Break) &&
            p0.device == platform::DeviceKind::KeyboardMouse)
            window->setMouseCaptured(true);
        else if (window->isMouseCaptured() && (p0.wasPressed(platform::Action::Pause) || ev.focusLost))
            window->setMouseCaptured(false);

        const f64 t = nowSeconds() - start;
        for (u32 i = 0; i < args.players; ++i) {
            const platform::InputSnapshot in =
                args.autopilot ? autopilotInput(i, t, dt, cams[i].camera) : inputs[i];
            cams[i].update(in, dt);

            const vec3 p = cams[i].camera.position;
            heads[i].clear();
            sandbox::appendBox(heads[i], p - vec3(0.3f), p + vec3(0.3f), kPlayerColors[i]);
            targets[i] = pickGroundVoxel(cams[i].camera.crosshairRay(), kReach);
            targetBoxes[i].clear();
            if (targets[i])
                sandbox::appendBox(targetBoxes[i], vec3(*targets[i]) - vec3(0.02f),
                                   vec3(*targets[i]) + vec3(1.02f), kPlayerColors[i]);
        }

        int outW = 0;
        int outH = 0;
        SDL_GetCurrentRenderOutputSize(renderer, &outW, &outH);
        SDL_SetRenderViewport(renderer, nullptr);
        SDL_SetRenderDrawColor(renderer, 18, 16, 22, 255);
        SDL_RenderClear(renderer);

        const auto layout = render::splitScreenLayout(args.players);
        for (u32 i = 0; i < args.players; ++i) {
            const render::Viewport& vp = layout[i];
            const SDL_Rect rect{static_cast<int>(vp.x * static_cast<f32>(outW)),
                                static_cast<int>(vp.y * static_cast<f32>(outH)),
                                static_cast<int>(vp.width * static_cast<f32>(outW)),
                                static_cast<int>(vp.height * static_cast<f32>(outH))};
            SDL_SetRenderViewport(renderer, &rect);
            const vec2 size(static_cast<f32>(rect.w), static_cast<f32>(rect.h));
            const f32 aspect = size.y > 0.0f ? size.x / size.y : 1.0f;
            const client::FirstPersonCamera& cam = cams[i].camera;
            const mat4 viewProj = cam.projectionMatrix(aspect) * cam.viewMatrix();

            drawLines(viewProj, world, size);
            for (u32 j = 0; j < args.players; ++j)
                if (j != i) // a player's own head box would fill its screen
                    drawLines(viewProj, heads[j], size);
            drawLines(viewProj, targetBoxes[i], size);

            // Crosshair at the viewport centre: the pick ray goes through this pixel.
            const vec2 c = size * 0.5f;
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
            SDL_RenderLine(renderer, c.x - 8.0f, c.y, c.x + 8.0f, c.y);
            SDL_RenderLine(renderer, c.x, c.y - 8.0f, c.x, c.y + 8.0f);

            const platform::InputSnapshot& in = inputs[i];
            setColor(renderer, kPlayerColors[i]);
            const std::string line1 =
                std::format("P{} {}  pos {:.1f} {:.1f} {:.1f}  yaw {:.0f} pitch {:.0f}", i + 1,
                            args.autopilot ? "autopilot" : deviceName(in.device), cam.position.x,
                            cam.position.y, cam.position.z, glm::degrees(cam.yaw), glm::degrees(cam.pitch));
            const std::string line2 =
                targets[i] ? std::format("target voxel {} {} {}", targets[i]->x, targets[i]->y, targets[i]->z)
                           : std::string("target: none");
            SDL_RenderDebugText(renderer, 8.0f, 8.0f, line1.c_str());
            SDL_RenderDebugText(renderer, 8.0f, 20.0f, line2.c_str());
            if (i == 0 && !window->isMouseCaptured() && !args.autopilot)
                SDL_RenderDebugText(renderer, 8.0f, 32.0f, "click to capture the mouse, Esc to release");

            // Viewport border so split-screen edges are visible.
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            const SDL_FRect border{0.0f, 0.0f, size.x, size.y};
            SDL_RenderRect(renderer, &border);
        }

        if (!args.screenshotDir.empty() && args.screenshotEvery > 0 && frame % args.screenshotEvery == 0) {
            SDL_SetRenderViewport(renderer, nullptr);
            if (SDL_Surface* shot = SDL_RenderReadPixels(renderer, nullptr)) {
                const std::string path = std::format("{}/frame_{:05}.bmp", args.screenshotDir, frame);
                if (!SDL_SaveBMP(shot, path.c_str()))
                    DC_LOG_WARN("could not save {}: {}", path, SDL_GetError());
                SDL_DestroySurface(shot);
            }
        }
        SDL_RenderPresent(renderer);
    }

    SDL_DestroyRenderer(renderer);
    DC_LOG_INFO("camera sandbox exiting cleanly");
    return EXIT_SUCCESS;
}
