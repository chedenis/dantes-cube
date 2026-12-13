#pragma once
// Transports carry opaque byte messages between the server and clients (frozen).
// Two implementations: in-process loopback (single player, split screen, tests)
// and GameNetworkingSockets over UDP (online). Game code never knows which.

#include <memory>
#include <span>
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/net/protocol.hpp"

namespace dc::net {

struct TransportEvent {
    enum class Type : u8 { Connected, Disconnected, Data };
    Type type = Type::Data;
    ConnectionId connection = 0;
    Channel channel = Channel::Reliable;
    std::vector<std::byte> payload;
};

struct TransportStats {
    u64 bytesSent = 0;
    u64 bytesReceived = 0;
    u64 messagesSent = 0;
    u64 messagesReceived = 0;
    f32 rttMs = 0.0f;
    f32 lossPercent = 0.0f;
};

// Simulated network conditions, for lag and loss tests in CI.
struct LinkConditions {
    f32 latencyMs = 0.0f;      // one way
    f32 jitterMs = 0.0f;
    f32 lossPercent = 0.0f;    // unreliable channel only; reliable channels are delayed instead
    f32 duplicatePercent = 0.0f;
    u64 randomSeed = 1;        // deterministic loss pattern
};

class Transport : NonCopyable {
public:
    virtual ~Transport() = default;

    virtual bool isServer() const = 0;

    // Queues a message. On a client, connection is kServerConnection.
    virtual bool send(ConnectionId connection, Channel channel, std::span<const std::byte> payload) = 0;
    // Appends everything that arrived since the last call (connects, disconnects, messages).
    virtual void receive(std::vector<TransportEvent>& out) = 0;
    // Sends queued data; call once per frame or tick.
    virtual void flush() = 0;

    virtual void disconnect(ConnectionId connection) = 0;
    virtual TransportStats stats(ConnectionId connection) const = 0;
};

// In-process network: one server endpoint and any number of client endpoints.
// The LoopbackNetwork must outlive every transport it creates.
class LoopbackNetwork : NonCopyable {
public:
    explicit LoopbackNetwork(const LinkConditions& conditions = {});
    ~LoopbackNetwork();

    std::unique_ptr<Transport> createServer();
    std::unique_ptr<Transport> connectClient();

    void setConditions(const LinkConditions& conditions);
    // Advances simulated time for latency (tests call this; real games use wall time).
    void advanceTime(f64 seconds);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// GameNetworkingSockets. Return nullptr when built without DC_WITH_GNS or on failure.
std::unique_ptr<Transport> createGnsServer(u16 port = kDefaultPort);
std::unique_ptr<Transport> createGnsClient(const std::string& address); // "host:port"

} // namespace dc::net
