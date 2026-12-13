// WS8: GameNetworkingSockets transport. Built only as a stub until DC_WITH_GNS is on.

#include "dc/core/log.hpp"
#include "dc/net/transport.hpp"

namespace dc::net {

std::unique_ptr<Transport> createGnsServer(u16 port) {
    DC_LOG_WARN("net: GameNetworkingSockets transport not built (port {})", port);
    return nullptr;
}

std::unique_ptr<Transport> createGnsClient(const std::string& address) {
    DC_LOG_WARN("net: GameNetworkingSockets transport not built (address {})", address);
    return nullptr;
}

} // namespace dc::net
