// WS0 stub: runs fixed ticks with no connected clients. WS8 handles
// ClientHello/ServerWelcome, commands, replication and disconnects.

#include "dc/sim/server.hpp"

#include "dc/core/time.hpp"

namespace dc::sim {

struct Server::Impl {
    Impl(const world::BlockRegistry& r, const ServerConfig& c, std::unique_ptr<net::Transport> t)
        : config(c), sim(r, c.sim), transport(std::move(t)), ticker(c.sim.tickRateHz) {}
    ServerConfig config;
    Sim sim;
    std::unique_ptr<net::Transport> transport;
    net::Replicator replicator;
    FixedTicker ticker;
    std::vector<net::TransportEvent> events;
    f32 lastTickMs = 0.0f;
};

Server::Server(const world::BlockRegistry& registry, const ServerConfig& config,
               std::unique_ptr<net::Transport> transport)
    : m_impl(std::make_unique<Impl>(registry, config, std::move(transport))) {}
Server::~Server() = default;

void Server::update(f64 elapsedSeconds) {
    if (m_impl->transport) {
        m_impl->events.clear();
        m_impl->transport->receive(m_impl->events); // TODO(WS8): handle events
    }
    m_impl->ticker.advance(elapsedSeconds);
    while (m_impl->ticker.consumeTick()) {
        Stopwatch sw;
        m_impl->sim.tick({});
        m_impl->lastTickMs = static_cast<f32>(sw.elapsedMilliseconds());
    }
    if (m_impl->transport)
        m_impl->transport->flush();
}

Sim& Server::sim() { return m_impl->sim; }
const Sim& Server::sim() const { return m_impl->sim; }

ServerStats Server::stats() const {
    ServerStats s;
    s.players = static_cast<u32>(m_impl->sim.players().size());
    s.tick = m_impl->sim.currentTick();
    s.lastTickMs = m_impl->lastTickMs;
    return s;
}

} // namespace dc::sim
