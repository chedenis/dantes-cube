// WS0 stub: messages encode to their type byte only and do not decode.
// WS8 implements the full little-endian encoding here.

#include "dc/net/protocol.hpp"

namespace dc::net {

MessageType messageType(const Message& m) {
    return std::visit(
        [](const auto& msg) {
            using T = std::decay_t<decltype(msg)>;
            if constexpr (std::is_same_v<T, ClientHello>)
                return MessageType::ClientHello;
            else if constexpr (std::is_same_v<T, ServerWelcome>)
                return MessageType::ServerWelcome;
            else if constexpr (std::is_same_v<T, ClientCommands>)
                return MessageType::ClientCommands;
            else if constexpr (std::is_same_v<T, ServerUpdate>)
                return MessageType::ServerUpdate;
            else
                return MessageType::Disconnect;
        },
        m);
}

std::vector<std::byte> encodeMessage(const Message& m) {
    return {static_cast<std::byte>(messageType(m))}; // TODO(WS8): payload
}

std::optional<Message> decodeMessage(std::span<const std::byte>) {
    return std::nullopt; // TODO(WS8)
}

} // namespace dc::net
