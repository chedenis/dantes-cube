// WS0 stub: produces one static view per local player. WS7 builds the real
// frame loop (commands, prediction, meshing jobs, uploads) on top of WS4/WS8.

#include "dc/client/client.hpp"

#include "dc/client/camera.hpp"
#include "dc/core/profile.hpp"

#include <algorithm>

namespace dc::client {

struct Client::Impl {
    ClientDeps deps;
    ClientConfig config;
    std::vector<FirstPersonCamera> cameras;
    std::vector<render::View> views;
    ClientState state = ClientState::Connecting;
};

Client::Client(ClientDeps deps, const ClientConfig& config) : m_impl(std::make_unique<Impl>()) {
    m_impl->deps = std::move(deps);
    m_impl->config = config;
    const usize n = std::clamp<usize>(config.localPlayerNames.size(), 1, platform::kMaxLocalPlayers);
    m_impl->cameras.resize(n);
    for (FirstPersonCamera& c : m_impl->cameras)
        c.position = vec3(0.5f, 1.62f, 0.5f);
}

Client::~Client() = default;

std::span<const render::View> Client::frame(f32 dt, std::span<const platform::InputSnapshot> inputs, f32 aspect) {
    DC_PROFILE_ZONE();
    (void)dt;
    const auto n = static_cast<u32>(m_impl->cameras.size());
    const auto layout = render::splitScreenLayout(n);
    const f32 dist = n > 1 ? m_impl->config.viewDistanceSplitScreen : m_impl->config.viewDistanceSingle;
    m_impl->views.clear();
    for (u32 i = 0; i < n; ++i) {
        FirstPersonCamera& cam = m_impl->cameras[i];
        if (i < inputs.size() && inputs[i].connected)
            cam.addLook(inputs[i].look);
        const render::Viewport& vp = layout[i];
        const f32 vpAspect = aspect * (vp.width / vp.height);
        m_impl->views.push_back(cam.makeView(vp, vpAspect, dist));
    }
    return m_impl->views;
}

ClientState Client::state() const { return m_impl->state; }
u32 Client::localPlayerCount() const { return static_cast<u32>(m_impl->cameras.size()); }

} // namespace dc::client
