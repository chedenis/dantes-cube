#pragma once
// The game client (frozen interface): 1-4 local players sharing one replicated
// world. Each frame it turns input into PlayerCommands, predicts its own
// players, applies server updates, schedules meshing for dirty chunks, uploads
// finished meshes and returns one View per local player.

#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "dc/core/jobs.hpp"
#include "dc/core/types.hpp"
#include "dc/net/transport.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/renderer.hpp"
#include "dc/world/block.hpp"

namespace dc::client {

struct ClientConfig {
    std::vector<std::string> localPlayerNames{"Player 1"}; // 1..4
    f32 viewDistanceSplitScreen = 320.0f;  // metres per view with 2+ players (10 chunks)
    f32 viewDistanceSingle = 512.0f;       // 16 chunks
    u32 maxMeshJobsPerFrame = 32;
    u32 maxUploadsPerFrame = 64;
    // glTF/GLB model drawn for every player (other players always, your own
    // in third person). Empty or unloadable: players are drawn as box models.
    std::filesystem::path avatarModel;
    f32 avatarHeight = 1.8f;           // metres, matches the player's collision height
    f32 avatarYawDegrees = 180.0f;     // turn applied at load; Tripo exports face +Z, players face -Z
    bool startInThirdPerson = false;   // Action::ToggleCamera switches per player
    f32 thirdPersonDistance = 3.5f;    // metres behind the eye, shortened by walls
    // Folder of creature models (game/assets/models/townsfolk: villager
    // variants and animals, see docs/townsfolk.md). Empty, or a file missing:
    // that creature is drawn as its box model.
    std::filesystem::path figureModels;
};

struct ClientDeps {
    const world::BlockRegistry* registry = nullptr;
    render::Renderer* renderer = nullptr;
    JobSystem* jobs = nullptr;
    std::unique_ptr<net::Transport> transport; // loopback or GNS
};

enum class ClientState : u8 { Connecting, Connected, Disconnected };

class Client : NonCopyable {
public:
    Client(ClientDeps deps, const ClientConfig& config);
    ~Client();

    // inputs: one snapshot per local player (from platform::Window::inputs()).
    // aspect: framebuffer width / height. Returns the views to pass to Renderer::render.
    std::span<const render::View> frame(f32 dt, std::span<const platform::InputSnapshot> inputs, f32 aspect);

    ClientState state() const;
    u32 localPlayerCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dc::client
