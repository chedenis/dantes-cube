// WS0 stub: endpoints accept sends and never deliver anything.
// WS8 implements in-process queues with LinkConditions here.

#include "dc/net/transport.hpp"

namespace dc::net {
namespace {

class NullTransport final : public Transport {
public:
    explicit NullTransport(bool server) : m_server(server) {}
    bool isServer() const override { return m_server; }
    bool send(ConnectionId, Channel, std::span<const std::byte>) override { return true; }
    void receive(std::vector<TransportEvent>&) override {}
    void flush() override {}
    void disconnect(ConnectionId) override {}
    TransportStats stats(ConnectionId) const override { return {}; }

private:
    bool m_server;
};

} // namespace

struct LoopbackNetwork::Impl {
    LinkConditions conditions;
};

LoopbackNetwork::LoopbackNetwork(const LinkConditions& conditions) : m_impl(std::make_unique<Impl>()) {
    m_impl->conditions = conditions;
}
LoopbackNetwork::~LoopbackNetwork() = default;

std::unique_ptr<Transport> LoopbackNetwork::createServer() { return std::make_unique<NullTransport>(true); }
std::unique_ptr<Transport> LoopbackNetwork::connectClient() { return std::make_unique<NullTransport>(false); }
void LoopbackNetwork::setConditions(const LinkConditions& c) { m_impl->conditions = c; }
void LoopbackNetwork::advanceTime(f64) {}

} // namespace dc::net
