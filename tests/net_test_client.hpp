#pragma once
// Minimal headless game client for multiplayer tests: the client side of the
// protocol (hello, welcome, commands, updates) without rendering or input.
// The real client (engine/client) follows the same steps.

#include "dc/net/client_world.hpp"
#include "dc/net/protocol.hpp"
#include "dc/net/transport.hpp"

#include <string>
#include <utility>
#include <vector>

namespace dc::test {

class NetTestClient {
public:
    NetTestClient(const world::BlockRegistry& registry, std::unique_ptr<net::Transport> transport,
                  std::vector<std::string> names)
        : m_transport(std::move(transport)), m_world(registry), m_names(std::move(names)) {}

    bool valid() const { return m_transport != nullptr; }
    bool welcomed() const { return !m_players.empty(); }
    bool disconnected() const { return m_disconnected; }
    const std::string& disconnectReason() const { return m_reason; }
    const std::vector<net::PlayerId>& players() const { return m_players; }
    net::ClientWorld& world() { return m_world; }
    net::Transport& transport() { return *m_transport; }
    // Chat the server sent this client, in order; say() goes with the next tick (player 0).
    const std::vector<net::ChatMessage>& chat() const { return m_chat; }
    void say(std::string line) { m_say = std::move(line); }

    // Handles everything that arrived.
    void pump() {
        m_events.clear();
        m_transport->receive(m_events);
        for (net::TransportEvent& e : m_events) {
            if (e.type == net::TransportEvent::Type::Connected) {
                net::ClientHello hello;
                hello.localPlayerNames = m_names;
                send(net::Channel::Reliable, hello);
            } else if (e.type == net::TransportEvent::Type::Disconnected) {
                m_disconnected = true;
            } else if (auto msg = net::decodeMessage(e.payload)) {
                if (auto* w = std::get_if<net::ServerWelcome>(&*msg))
                    m_players = w->players;
                else if (auto* u = std::get_if<net::ServerUpdate>(&*msg)) {
                    m_world.apply(*u);
                    m_chat.insert(m_chat.end(), u->chat.begin(), u->chat.end());
                }
                else if (auto* d = std::get_if<net::Disconnect>(&*msg)) {
                    m_reason = d->reason;
                    m_disconnected = true;
                }
            }
        }
        m_transport->flush();
    }

    // Sends one command per local player (index 0 gets `edit` and `inventory`), repeating unacknowledged ones.
    void tick(const net::EditRequest& edit = {}, const world::MoveInput& move = {},
              const net::InventoryRequest& inventory = {}, u8 selectedSlot = 0, const net::SignEditRequest& sign = {}) {
        if (!welcomed())
            return;
        ++m_sequence;
        for (usize i = 0; i < m_players.size(); ++i) {
            net::PlayerCommand c;
            c.player = m_players[i];
            c.sequence = m_sequence;
            c.move = move;
            if (i == 0) {
                c.edit = edit;
                c.inventory = inventory;
                c.selectedSlot = selectedSlot;
                c.sign = sign;
                c.chat = std::exchange(m_say, {});
            }
            m_unacked.push_back(c);
        }
        std::erase_if(m_unacked, [&](const net::PlayerCommand& c) {
            auto ack = m_world.latestAck(c.player);
            return (ack && c.sequence <= ack->lastSequence) || c.sequence + 8 < m_sequence;
        });
        net::ClientCommands cmds;
        cmds.commands = m_unacked;
        send(net::Channel::Unreliable, cmds);
        m_transport->flush();
    }

private:
    void send(net::Channel ch, const net::Message& m) {
        const auto bytes = net::encodeMessage(m);
        m_transport->send(net::kServerConnection, ch, bytes);
    }

    std::unique_ptr<net::Transport> m_transport;
    net::ClientWorld m_world;
    std::vector<std::string> m_names;
    std::vector<net::PlayerId> m_players;
    std::vector<net::PlayerCommand> m_unacked;
    std::vector<net::TransportEvent> m_events;
    std::vector<net::ChatMessage> m_chat;
    std::string m_say;
    u32 m_sequence = 0;
    bool m_disconnected = false;
    std::string m_reason;
};

} // namespace dc::test
