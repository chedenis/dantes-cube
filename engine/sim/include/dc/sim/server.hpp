#pragma once
// Game server = Sim + Transport + Replicator (frozen interface). The same class
// runs inside the client process (single player, split screen, player-hosted)
// and as the headless dedicated server.

#include <memory>

#include "dc/core/types.hpp"
#include "dc/net/replicator.hpp"
#include "dc/net/transport.hpp"
#include "dc/sim/sim.hpp"

namespace dc::sim {

struct ServerConfig {
    SimConfig sim;
    u32 maxClients = 8;
    u32 maxPlayersPerClient = 4;
};

struct ServerStats {
    u32 clients = 0;
    u32 players = 0;
    net::Tick tick = 0;
    f32 lastTickMs = 0.0f;
};

class Server : NonCopyable {
public:
    Server(const world::BlockRegistry& registry, const ServerConfig& config, std::unique_ptr<net::Transport> transport);
    ~Server();

    // Call as often as you like with elapsed real time: handles connections and
    // messages, runs as many fixed ticks as are due, and sends updates.
    void update(f64 elapsedSeconds);

    Sim& sim();
    const Sim& sim() const;
    ServerStats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dc::sim
