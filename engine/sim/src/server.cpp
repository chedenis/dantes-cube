// Game server: Sim + Transport + Replicator (WS8).
//
// Connection flow: transport Connected -> client sends ClientHello (reliable)
// -> server adds one sim player per local player name and answers with
// ServerWelcome -> client streams ClientCommands (unreliable, each packet
// repeating recent unacknowledged commands) -> every tick the server sends:
//   * Channel::Reliable  : ServerUpdate with chunks, unloads, edits, sign text, despawns
//                          (ordered, so an edit never overtakes its chunk);
//   * Channel::Unreliable: ServerUpdate with entity states and command acks
//                          (latest wins; ClientWorld ignores stale ones).

#include "dc/sim/server.hpp"

#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"
#include "dc/core/time.hpp"

#include <algorithm>
#include <deque>
#include <unordered_map>
#include <unordered_set>

namespace dc::sim {
namespace {

constexpr usize kMaxCommandsPerTick = 3; // per player; absorbs jitter, caps speed hacks
constexpr usize kMaxQueuedCommands = 64; // per player

struct ClientConn {
    bool welcomed = false;
    std::vector<net::PlayerId> players;
};

} // namespace

struct Server::Impl {
    Impl(const world::BlockRegistry& r, const ServerConfig& c, std::unique_ptr<net::Transport> t)
        : config(c), sim(r, c.sim), transport(std::move(t)), ticker(c.sim.tickRateHz) {}

    ServerConfig config;
    Sim sim;
    std::unique_ptr<net::Transport> transport;
    net::Replicator replicator;
    FixedTicker ticker;
    std::vector<net::TransportEvent> events;
    std::unordered_map<net::ConnectionId, ClientConn> clients;
    std::unordered_map<net::PlayerId, net::ConnectionId> playerOwner;
    std::unordered_map<net::PlayerId, std::deque<net::PlayerCommand>> queued;
    std::vector<net::PlayerCommand> tickCommands; // scratch
    f32 lastTickMs = 0.0f;

    void send(net::ConnectionId c, net::Channel ch, const net::Message& m) {
        const std::vector<std::byte> bytes = net::encodeMessage(m);
        transport->send(c, ch, bytes);
    }
    void kick(net::ConnectionId c, std::string reason) {
        DC_LOG_INFO("server: disconnecting {}: {}", c, reason);
        send(c, net::Channel::Reliable, net::Disconnect{std::move(reason)});
        transport->flush();
        transport->disconnect(c);
        dropClient(c);
    }
    void dropClient(net::ConnectionId c) {
        auto it = clients.find(c);
        if (it == clients.end())
            return;
        for (net::PlayerId p : it->second.players) {
            sim.removePlayer(p);
            playerOwner.erase(p);
            queued.erase(p);
        }
        replicator.removeClient(c);
        clients.erase(it);
    }

    void handleEvents();
    void handleHello(net::ConnectionId c, const net::ClientHello& hello);
    void handleCommands(net::ConnectionId c, const net::ClientCommands& cmds);
    void runTick();
    void replicate(const TickResult& result);
};

void Server::Impl::handleEvents() {
    events.clear();
    transport->receive(events);
    for (net::TransportEvent& e : events) {
        switch (e.type) {
        case net::TransportEvent::Type::Connected:
            if (clients.size() >= config.maxClients) {
                kick(e.connection, "server full");
                break;
            }
            clients.try_emplace(e.connection);
            DC_LOG_INFO("server: connection {} opened", e.connection);
            break;
        case net::TransportEvent::Type::Disconnected:
            DC_LOG_INFO("server: connection {} closed", e.connection);
            dropClient(e.connection);
            break;
        case net::TransportEvent::Type::Data: {
            if (!clients.contains(e.connection))
                break;
            std::optional<net::Message> msg = net::decodeMessage(e.payload);
            if (!msg) {
                DC_LOG_WARN("server: malformed message from {}", e.connection);
                break;
            }
            if (auto* hello = std::get_if<net::ClientHello>(&*msg))
                handleHello(e.connection, *hello);
            else if (auto* cmds = std::get_if<net::ClientCommands>(&*msg))
                handleCommands(e.connection, *cmds);
            else if (std::holds_alternative<net::Disconnect>(*msg)) {
                transport->disconnect(e.connection);
                dropClient(e.connection);
            }
            break;
        }
        }
    }
}

void Server::Impl::handleHello(net::ConnectionId c, const net::ClientHello& hello) {
    ClientConn& conn = clients[c];
    if (conn.welcomed)
        return;
    if (hello.protocolVersion != net::kProtocolVersion) {
        kick(c,
             std::format("protocol version {} (server is {})", hello.protocolVersion, net::kProtocolVersion));
        return;
    }
    if (hello.localPlayerNames.empty() || hello.localPlayerNames.size() > config.maxPlayersPerClient) {
        kick(c, std::format("{} local players (1..{} allowed)", hello.localPlayerNames.size(),
                            config.maxPlayersPerClient));
        return;
    }
    net::ServerWelcome welcome;
    welcome.tick = sim.currentTick();
    welcome.tickRateHz = config.sim.tickRateHz;
    welcome.worldSeed = sim.config().seed.value; // a loaded world keeps its saved seed
    welcome.contentHash = sim.config().content ? sim.config().content->hash : 0;
    welcome.hardcore = sim.hardcore();
    for (const std::string& name : hello.localPlayerNames) {
        const net::PlayerId p = sim.addPlayer(name);
        conn.players.push_back(p);
        playerOwner[p] = c;
        welcome.players.push_back(p);
        DC_LOG_INFO("server: player {} '{}' joined on connection {}", p, name, c);
    }
    conn.welcomed = true;
    replicator.addClient(c);
    send(c, net::Channel::Reliable, welcome);
}

void Server::Impl::handleCommands(net::ConnectionId c, const net::ClientCommands& cmds) {
    for (const net::PlayerCommand& cmd : cmds.commands) {
        auto owner = playerOwner.find(cmd.player);
        if (owner == playerOwner.end() || owner->second != c)
            continue; // not this connection's player
        const PlayerInfo* info = sim.player(cmd.player);
        if (!info || cmd.sequence <= info->lastSequence)
            continue;
        std::deque<net::PlayerCommand>& q = queued[cmd.player];
        auto at = std::lower_bound(q.begin(), q.end(), cmd.sequence,
                                   [](const net::PlayerCommand& x, u32 seq) { return x.sequence < seq; });
        if (at != q.end() && at->sequence == cmd.sequence)
            continue; // repeated copy
        q.insert(at, cmd);
        while (q.size() > kMaxQueuedCommands)
            q.pop_front();
    }
}

void Server::Impl::runTick() {
    tickCommands.clear();
    for (auto& [player, q] : queued) {
        const PlayerInfo* info = sim.player(player);
        while (!q.empty() && info && q.front().sequence <= info->lastSequence)
            q.pop_front();
        for (usize i = 0; i < kMaxCommandsPerTick && !q.empty(); ++i) {
            tickCommands.push_back(q.front());
            q.pop_front();
        }
    }
    Stopwatch sw;
    const TickResult result = sim.tick(tickCommands);
    lastTickMs = static_cast<f32>(sw.elapsedMilliseconds());
    if (transport)
        replicate(result);
}

void Server::Impl::replicate(const TickResult& result) {
    DC_PROFILE_ZONE();
    std::vector<world::ChunkCoord> wanted;
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> seen;
    std::vector<net::CommandAck> acks;
    std::vector<net::InventorySnapshot> inventories;
    std::vector<net::ContainerSnapshot> containers;
    std::vector<net::PlayerHome> homes;
    std::vector<net::EffectsSnapshot> effects;
    std::vector<net::ChatMessage> chat;
    std::vector<net::ProgressSnapshot> progress;
    for (const net::ChatMessage& m : result.chat) // the console sees everything said
        if (m.to == net::kInvalidPlayer)
            DC_LOG_INFO("chat: {}{}{}", m.fromName, m.fromName.empty() ? "" : ": ", m.text);
    for (auto& [connection, conn] : clients) {
        if (!conn.welcomed)
            continue;
        // Union of the client's players' interest, interleaved so every split-screen view fills in evenly.
        wanted.clear();
        seen.clear();
        std::vector<std::vector<world::ChunkCoord>> lists;
        for (net::PlayerId p : conn.players)
            lists.push_back(sim.chunksNear(p));
        for (usize i = 0;; ++i) {
            bool any = false;
            for (const auto& l : lists)
                if (i < l.size()) {
                    any = true;
                    if (seen.insert(l[i]).second)
                        wanted.push_back(l[i]);
                }
            if (!any)
                break;
        }
        acks.clear();
        for (const net::CommandAck& a : result.acks)
            if (std::find(conn.players.begin(), conn.players.end(), a.player) != conn.players.end())
                acks.push_back(a);

        inventories.clear();
        for (const net::InventorySnapshot& inv : result.inventories)
            if (std::find(conn.players.begin(), conn.players.end(), inv.player) != conn.players.end())
                inventories.push_back(inv);
        containers.clear();
        for (const net::ContainerSnapshot& c : result.containers)
            if (std::find(conn.players.begin(), conn.players.end(), c.player) != conn.players.end())
                containers.push_back(c);
        effects.clear();
        for (const net::EffectsSnapshot& e : result.effects)
            if (std::find(conn.players.begin(), conn.players.end(), e.player) != conn.players.end())
                effects.push_back(e);

        chat.clear();
        for (const net::ChatMessage& m : result.chat)
            if (m.to == net::kInvalidPlayer || std::find(conn.players.begin(), conn.players.end(), m.to) != conn.players.end())
                chat.push_back(m);

        progress.clear();
        for (const net::ProgressSnapshot& p : result.progress)
            if (std::find(conn.players.begin(), conn.players.end(), p.player) != conn.players.end())
                progress.push_back(p);

        net::ReplicationInput in;
        in.tick = result.tick;
        in.world = &sim.world();
        in.wantedChunks = wanted;
        in.entities = result.entities;
        in.edits = result.edits;
        in.acks = acks;
        in.inventories = inventories;
        in.containers = containers;
        in.effects = effects;
        in.signs = &sim.signs();
        in.signEdits = result.signs;
        in.chat = chat;
        in.progress = progress;
        in.dayClock = sim.dayClock();
        in.dayLength = sim.dayLengthTicks();
        homes.clear();
        for (net::PlayerId p : conn.players)
            homes.push_back(sim.home(p));
        in.homes = homes;
        in.map = &sim.map();
        net::ServerUpdate full = replicator.buildUpdate(connection, in);

        if (!full.chunks.empty() || !full.unloadChunks.empty() || !full.edits.empty() ||
            !full.despawned.empty() || !full.inventories.empty() || !full.containers.empty() || !full.effects.empty() ||
            !full.signs.empty() || !full.chat.empty() || !full.progress.empty() ||
            !full.homes.empty() || !full.mapTiles.empty()) {
            net::ServerUpdate ordered;
            ordered.tick = full.tick;
            ordered.edits = std::move(full.edits);
            ordered.chunks = std::move(full.chunks);
            ordered.unloadChunks = std::move(full.unloadChunks);
            ordered.despawned = std::move(full.despawned);
            ordered.inventories = std::move(full.inventories);
            ordered.containers = std::move(full.containers);
            ordered.effects = std::move(full.effects);
            ordered.signs = std::move(full.signs);
            ordered.chat = std::move(full.chat);
            ordered.progress = std::move(full.progress);
            ordered.dayClock = full.dayClock;
            ordered.dayLength = full.dayLength;
            ordered.homes = std::move(full.homes);
            ordered.mapTiles = std::move(full.mapTiles);
            send(connection, net::Channel::Reliable, ordered);
        }
        net::ServerUpdate latest;
        latest.tick = full.tick;
        latest.entities = std::move(full.entities);
        latest.acks = std::move(full.acks);
        latest.dayClock = full.dayClock;
        latest.dayLength = full.dayLength;
        send(connection, net::Channel::Unreliable, latest);
    }
}

Server::Server(const world::BlockRegistry& registry, const ServerConfig& config,
               std::unique_ptr<net::Transport> transport)
    : m_impl(std::make_unique<Impl>(registry, config, std::move(transport))) {}
Server::~Server() {
    if (m_impl->transport) {
        for (auto& [c, conn] : m_impl->clients)
            m_impl->send(c, net::Channel::Reliable, net::Disconnect{"server shutting down"});
        m_impl->transport->flush();
    }
}

void Server::update(f64 elapsedSeconds) {
    DC_PROFILE_ZONE();
    if (m_impl->transport)
        m_impl->handleEvents();
    m_impl->ticker.advance(elapsedSeconds);
    while (m_impl->ticker.consumeTick())
        m_impl->runTick();
    if (m_impl->transport)
        m_impl->transport->flush();
}

Sim& Server::sim() {
    return m_impl->sim;
}
const Sim& Server::sim() const {
    return m_impl->sim;
}

ServerStats Server::stats() const {
    ServerStats s;
    s.clients = static_cast<u32>(std::count_if(m_impl->clients.begin(), m_impl->clients.end(),
                                               [](const auto& kv) { return kv.second.welcomed; }));
    s.players = static_cast<u32>(m_impl->sim.players().size());
    s.tick = m_impl->sim.currentTick();
    s.lastTickMs = m_impl->lastTickMs;
    return s;
}

} // namespace dc::sim
