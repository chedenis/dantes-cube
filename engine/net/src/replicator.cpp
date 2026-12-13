// WS0 stub: forwards edits, entities and acks; sends no chunks. WS8 adds
// per-client chunk tracking, bandwidth caps and interest filtering.

#include "dc/net/replicator.hpp"

#include <unordered_set>

namespace dc::net {

struct Replicator::Impl {
    ReplicatorSettings settings;
    std::unordered_set<ConnectionId> clients;
};

Replicator::Replicator(const ReplicatorSettings& settings) : m_impl(std::make_unique<Impl>()) {
    m_impl->settings = settings;
}
Replicator::~Replicator() = default;

void Replicator::addClient(ConnectionId c) { m_impl->clients.insert(c); }
void Replicator::removeClient(ConnectionId c) { m_impl->clients.erase(c); }

ServerUpdate Replicator::buildUpdate(ConnectionId, const ReplicationInput& in) {
    ServerUpdate u;
    u.tick = in.tick;
    u.acks.assign(in.acks.begin(), in.acks.end());
    u.entities.assign(in.entities.begin(), in.entities.end());
    u.edits.assign(in.edits.begin(), in.edits.end());
    return u; // TODO(WS8): chunk snapshots for wantedChunks not yet sent, unloads
}

} // namespace dc::net
