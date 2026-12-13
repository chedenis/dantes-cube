// In-process transport (WS8): single player, split screen and tests.
//
// One LoopbackNetwork holds a server endpoint and any number of client
// endpoints. send() queues on the sender; flush() puts the packets "on the
// wire" with a delivery time from LinkConditions; receive() hands over every
// packet whose time has come. Simulated time only moves in advanceTime(), so
// with the default zero-latency conditions everything flushed is delivered on
// the next receive() and tests are fully deterministic.
//
// Reliable channels (Reliable, Chunks) are never lost and stay ordered per
// connection and channel; "loss" on them costs one extra round trip instead.
// The Unreliable channel can drop, duplicate and reorder (jitter).

#include "dc/core/assert.hpp"
#include "dc/net/transport.hpp"

#include <algorithm>
#include <array>
#include <mutex>
#include <random>
#include <unordered_map>

namespace dc::net {
namespace {
class LoopbackEndpoint;

struct NetState {
    struct Packet {
        f64 deliverAt = 0.0;
        u64 order = 0; // tie-break so equal times keep send order
        TransportEvent event;
    };
    struct Link {
        LoopbackEndpoint* client = nullptr;
        bool connected = true;
        std::array<f64, static_cast<usize>(Channel::Count)> laneTimeToServer{};
        std::array<f64, static_cast<usize>(Channel::Count)> laneTimeToClient{};
    };

    std::mutex mutex;
    LinkConditions conditions;
    std::mt19937_64 rng{1};
    f64 now = 0.0;
    u64 nextOrder = 0;
    ConnectionId nextConnection = 1;
    LoopbackEndpoint* server = nullptr;
    std::unordered_map<ConnectionId, Link> links;

    f64 deliveryTime(Link& link, Channel channel, bool toServer, bool& drop);
};

class LoopbackEndpoint final : public Transport {
public:
    LoopbackEndpoint(NetState& net, bool server, ConnectionId id) : m_net(net), m_server(server), m_id(id) {}

    ~LoopbackEndpoint() override {
        std::lock_guard lock(m_net.mutex);
        if (m_server) {
            m_net.server = nullptr;
            for (auto& [id, link] : m_net.links)
                if (link.connected && link.client) {
                    link.connected = false;
                    link.client->pushLocked(
                        {TransportEvent::Type::Disconnected, kServerConnection, Channel::Reliable, {}});
                }
        } else {
            auto it = m_net.links.find(m_id);
            if (it != m_net.links.end()) {
                if (it->second.connected && m_net.server)
                    m_net.server->pushLocked(
                        {TransportEvent::Type::Disconnected, m_id, Channel::Reliable, {}});
                m_net.links.erase(it);
            }
        }
    }

    bool isServer() const override { return m_server; }

    bool send(ConnectionId connection, Channel channel, std::span<const std::byte> payload) override {
        if (channel >= Channel::Count)
            return false;
        std::lock_guard lock(m_net.mutex);
        const ConnectionId link = m_server ? connection : m_id;
        auto it = m_net.links.find(link);
        if (it == m_net.links.end() || !it->second.connected)
            return false;
        m_outbox.push_back({link, channel, std::vector<std::byte>(payload.begin(), payload.end())});
        Stats& s = m_stats[link];
        s.t.bytesSent += payload.size();
        ++s.t.messagesSent;
        return true;
    }

    void receive(std::vector<TransportEvent>& out) override {
        std::lock_guard lock(m_net.mutex);
        // Deliver everything due, in time order.
        std::stable_sort(m_inflight.begin(), m_inflight.end(), [](const auto& a, const auto& b) {
            return a.deliverAt != b.deliverAt ? a.deliverAt < b.deliverAt : a.order < b.order;
        });
        usize due = 0;
        while (due < m_inflight.size() && m_inflight[due].deliverAt <= m_net.now)
            ++due;
        for (usize i = 0; i < due; ++i)
            m_events.push_back(std::move(m_inflight[i].event));
        m_inflight.erase(m_inflight.begin(), m_inflight.begin() + static_cast<std::ptrdiff_t>(due));

        for (TransportEvent& e : m_events) {
            if (e.type == TransportEvent::Type::Data) {
                Stats& s = m_stats[m_server ? e.connection : m_id];
                s.t.bytesReceived += e.payload.size();
                ++s.t.messagesReceived;
            }
            out.push_back(std::move(e));
        }
        m_events.clear();
    }

    void flush() override {
        std::lock_guard lock(m_net.mutex);
        for (Outgoing& o : m_outbox) {
            auto it = m_net.links.find(o.link);
            if (it == m_net.links.end() || !it->second.connected)
                continue;
            LoopbackEndpoint* dst = m_server ? it->second.client : m_net.server;
            if (!dst)
                continue;
            bool drop = false;
            const f64 at = m_net.deliveryTime(it->second, o.channel, !m_server, drop);
            if (drop) {
                ++m_stats[o.link].dropped;
                continue;
            }
            const ConnectionId from = m_server ? kServerConnection : o.link;
            const bool duplicate = o.channel == Channel::Unreliable &&
                                   m_net.conditions.duplicatePercent > 0.0f &&
                                   std::uniform_real_distribution<f32>(0.0f, 100.0f)(m_net.rng) <
                                       m_net.conditions.duplicatePercent;
            if (duplicate)
                dst->m_inflight.push_back(
                    {at, m_net.nextOrder++, {TransportEvent::Type::Data, from, o.channel, o.payload}});
            dst->m_inflight.push_back(
                {at, m_net.nextOrder++, {TransportEvent::Type::Data, from, o.channel, std::move(o.payload)}});
        }
        m_outbox.clear();
    }

    void disconnect(ConnectionId connection) override {
        std::lock_guard lock(m_net.mutex);
        const ConnectionId link = m_server ? connection : m_id;
        auto it = m_net.links.find(link);
        if (it == m_net.links.end() || !it->second.connected)
            return;
        it->second.connected = false;
        LoopbackEndpoint* peer = m_server ? it->second.client : m_net.server;
        if (peer)
            peer->pushLocked({TransportEvent::Type::Disconnected,
                              m_server ? kServerConnection : link,
                              Channel::Reliable,
                              {}});
        std::erase_if(m_outbox, [&](const Outgoing& o) { return o.link == link; });
    }

    TransportStats stats(ConnectionId connection) const override {
        std::lock_guard lock(m_net.mutex);
        auto it = m_stats.find(m_server ? connection : m_id);
        if (it == m_stats.end())
            return {};
        TransportStats t = it->second.t;
        t.rttMs = 2.0f * m_net.conditions.latencyMs;
        const u64 total = t.messagesSent;
        t.lossPercent =
            total ? 100.0f * static_cast<f32>(it->second.dropped) / static_cast<f32>(total) : 0.0f;
        return t;
    }

    // Caller holds the network mutex.
    void pushLocked(TransportEvent e) { m_events.push_back(std::move(e)); }

private:
    struct Outgoing {
        ConnectionId link;
        Channel channel;
        std::vector<std::byte> payload;
    };
    struct Stats {
        TransportStats t;
        u64 dropped = 0;
    };

    NetState& m_net;
    bool m_server;
    ConnectionId m_id; // client: its connection id on the server
    std::vector<Outgoing> m_outbox;
    std::vector<NetState::Packet> m_inflight; // addressed to this endpoint
    std::vector<TransportEvent> m_events;     // connects/disconnects not yet received
    std::unordered_map<ConnectionId, Stats> m_stats;
};

f64 NetState::deliveryTime(Link& link, Channel channel, bool toServer, bool& drop) {
    const LinkConditions& c = conditions;
    std::uniform_real_distribution<f64> unit(0.0, 1.0);
    f64 delay = c.latencyMs * 1e-3;
    if (c.jitterMs > 0.0f)
        delay += unit(rng) * c.jitterMs * 1e-3;
    const bool lost = c.lossPercent > 0.0f && unit(rng) * 100.0 < c.lossPercent;
    if (channel == Channel::Unreliable) {
        drop = lost;
        return now + delay;
    }
    // Reliable: a lost packet is resent after a round trip; order is kept per lane.
    if (lost)
        delay += 2.0 * c.latencyMs * 1e-3 + 0.010;
    auto& laneTime = toServer ? link.laneTimeToServer : link.laneTimeToClient;
    f64& last = laneTime[static_cast<usize>(channel)];
    last = std::max(last, now + delay);
    return last;
}

} // namespace

struct LoopbackNetwork::Impl : NetState {};

LoopbackNetwork::LoopbackNetwork(const LinkConditions& conditions) : m_impl(std::make_unique<Impl>()) {
    setConditions(conditions);
}

LoopbackNetwork::~LoopbackNetwork() {
    DC_ASSERT_MSG(!m_impl->server && m_impl->links.empty(),
                  "LoopbackNetwork destroyed before its transports");
}

std::unique_ptr<Transport> LoopbackNetwork::createServer() {
    std::lock_guard lock(m_impl->mutex);
    if (m_impl->server)
        return nullptr;
    auto server = std::make_unique<LoopbackEndpoint>(*m_impl, true, 0);
    m_impl->server = server.get();
    // Clients that connected before the server existed are announced now.
    for (auto& [id, link] : m_impl->links)
        if (link.connected)
            server->pushLocked({TransportEvent::Type::Connected, id, Channel::Reliable, {}});
    return server;
}

std::unique_ptr<Transport> LoopbackNetwork::connectClient() {
    std::lock_guard lock(m_impl->mutex);
    const ConnectionId id = m_impl->nextConnection++;
    auto client = std::make_unique<LoopbackEndpoint>(*m_impl, false, id);
    m_impl->links[id].client = client.get();
    client->pushLocked({TransportEvent::Type::Connected, kServerConnection, Channel::Reliable, {}});
    if (m_impl->server)
        m_impl->server->pushLocked({TransportEvent::Type::Connected, id, Channel::Reliable, {}});
    return client;
}

void LoopbackNetwork::setConditions(const LinkConditions& c) {
    std::lock_guard lock(m_impl->mutex);
    m_impl->conditions = c;
    m_impl->rng.seed(c.randomSeed);
}

void LoopbackNetwork::advanceTime(f64 seconds) {
    std::lock_guard lock(m_impl->mutex);
    m_impl->now += std::max(seconds, 0.0);
}

} // namespace dc::net
