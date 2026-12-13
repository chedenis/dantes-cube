// GameNetworkingSockets transport (WS8), built when DC_WITH_GNS is on.
//
// GNS gives reliable and unreliable messages over UDP with encryption,
// congestion control and fragmentation. Each Channel maps to a GNS lane:
// Reliable and Unreliable share the top priority; Chunks has a lower one so
// bulk data never starves gameplay messages sent on other lanes.
//
// GNS state is process-global (one library instance, one callback). Every
// transport registers its listen socket or client connection in a global
// table, and the status-change callback routes events through it, so a
// server and several clients can live in one process (tests, listen servers).

#include "dc/core/log.hpp"
#include "dc/net/transport.hpp"

#if DC_WITH_GNS

#include <algorithm>
#include <cstring>
#include <mutex>
#include <steam/isteamnetworkingutils.h>
#include <steam/steamnetworkingsockets.h>
#include <unordered_map>

namespace dc::net {
namespace {

constexpr int kLaneCount = static_cast<int>(Channel::Count);
constexpr int kLanePriorities[kLaneCount] = {0, 0, 1}; // Reliable, Unreliable, Chunks (lower = sooner)
constexpr u16 kLaneWeights[kLaneCount] = {1, 1, 1};
// 8x GNS's default, enough to stream chunks. Higher rates (4 MB/s and up) livelock GNS's
// service thread in Debug builds: it holds its lock sending and never gets to receive acks.
constexpr int kSendRateBytesPerSecond = 2 * 1024 * 1024;
constexpr int kSendBufferBytes = 16 * 1024 * 1024;

class GnsTransport;

struct GnsGlobal {
    std::recursive_mutex mutex; // guards everything here and all GNS calls that run callbacks
    int users = 0;
    std::unordered_map<HSteamListenSocket, GnsTransport*> listeners;
    std::unordered_map<HSteamNetConnection, GnsTransport*> clients;
};

GnsGlobal& global() {
    static GnsGlobal g;
    return g;
}

void debugOutput(ESteamNetworkingSocketsDebugOutputType type, const char* msg) {
    if (type <= k_ESteamNetworkingSocketsDebugOutputType_Error)
        DC_LOG_ERROR("gns: {}", msg);
    else if (type == k_ESteamNetworkingSocketsDebugOutputType_Warning)
        DC_LOG_WARN("gns: {}", msg);
    else
        DC_LOG_DEBUG("gns: {}", msg);
}

void onStatusChanged(SteamNetConnectionStatusChangedCallback_t* info);

// Caller holds global().mutex.
bool acquireLibrary() {
    GnsGlobal& g = global();
    if (g.users == 0) {
        SteamNetworkingErrMsg err{};
        if (!GameNetworkingSockets_Init(nullptr, err)) {
            DC_LOG_ERROR("net: GameNetworkingSockets_Init failed: {}", static_cast<const char*>(err));
            return false;
        }
        ISteamNetworkingUtils* u = SteamNetworkingUtils();
        u->SetDebugOutputFunction(k_ESteamNetworkingSocketsDebugOutputType_Warning, &debugOutput);
        u->SetGlobalCallback_SteamNetConnectionStatusChanged(&onStatusChanged);
        u->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_SendRateMax, kSendRateBytesPerSecond);
        u->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_SendBufferSize, kSendBufferBytes);
    }
    ++g.users;
    return true;
}

void releaseLibrary() {
    GnsGlobal& g = global();
    if (--g.users == 0)
        GameNetworkingSockets_Kill();
}

class GnsTransport final : public Transport {
public:
    explicit GnsTransport(bool server) : m_server(server) {}

    ~GnsTransport() override {
        std::lock_guard lock(global().mutex);
        ISteamNetworkingSockets* s = SteamNetworkingSockets();
        if (m_server) {
            for (const auto& [conn, open] : m_connections)
                s->CloseConnection(conn, 0, "server shutting down", true);
            if (m_listen != k_HSteamListenSocket_Invalid) {
                global().listeners.erase(m_listen);
                s->CloseListenSocket(m_listen);
            }
            if (m_pollGroup != k_HSteamNetPollGroup_Invalid)
                s->DestroyPollGroup(m_pollGroup);
        } else if (m_client != k_HSteamNetConnection_Invalid) {
            global().clients.erase(m_client);
            s->CloseConnection(m_client, 0, "client closed", true);
        }
        releaseLibrary();
    }

    bool listen(u16 port) {
        std::lock_guard lock(global().mutex);
        ISteamNetworkingSockets* s = SteamNetworkingSockets();
        SteamNetworkingIPAddr addr;
        addr.Clear();
        addr.m_port = port;
        m_listen = s->CreateListenSocketIP(addr, 0, nullptr);
        if (m_listen == k_HSteamListenSocket_Invalid) {
            DC_LOG_ERROR("net: cannot listen on UDP port {}", port);
            return false;
        }
        m_pollGroup = s->CreatePollGroup();
        global().listeners[m_listen] = this;
        DC_LOG_INFO("net: listening on UDP port {}", port);
        return true;
    }

    bool connect(const SteamNetworkingIPAddr& addr) {
        std::lock_guard lock(global().mutex);
        m_client = SteamNetworkingSockets()->ConnectByIPAddress(addr, 0, nullptr);
        if (m_client == k_HSteamNetConnection_Invalid)
            return false;
        global().clients[m_client] = this;
        return true;
    }

    bool isServer() const override { return m_server; }

    bool send(ConnectionId connection, Channel channel, std::span<const std::byte> payload) override {
        if (channel >= Channel::Count || payload.size() > k_cbMaxSteamNetworkingSocketsMessageSizeSend)
            return false;
        const HSteamNetConnection conn = m_server ? connection : m_client;
        if (conn == k_HSteamNetConnection_Invalid || (m_server && !m_connections.contains(conn)))
            return false;
        SteamNetworkingMessage_t* msg =
            SteamNetworkingUtils()->AllocateMessage(static_cast<int>(payload.size()));
        if (!payload.empty())
            std::memcpy(msg->m_pData, payload.data(), payload.size());
        msg->m_conn = conn;
        msg->m_nFlags = channel == Channel::Unreliable ? k_nSteamNetworkingSend_Unreliable
                                                       : k_nSteamNetworkingSend_Reliable;
        msg->m_idxLane = static_cast<u16>(channel);
        m_outbox.push_back(msg);
        Stats& st = m_stats[conn];
        st.bytesSent += payload.size();
        ++st.messagesSent;
        return true;
    }

    void flush() override {
        std::lock_guard lock(global().mutex);
        ISteamNetworkingSockets* s = SteamNetworkingSockets();
        if (!m_outbox.empty()) {
            m_results.resize(m_outbox.size());
            s->SendMessages(static_cast<int>(m_outbox.size()), m_outbox.data(), m_results.data(), true);
            for (usize i = 0; i < m_results.size(); ++i)
                if (m_results[i] < 0 && m_results[i] != -k_EResultNoConnection) // closed peers are routine
                    DC_LOG_WARN("net: send failed (EResult {})", -m_results[i]);
            m_outbox.clear(); // SendMessages takes ownership of every message
        }
        if (m_server) {
            for (const auto& [conn, open] : m_connections)
                s->FlushMessagesOnConnection(conn);
        } else if (m_client != k_HSteamNetConnection_Invalid) {
            s->FlushMessagesOnConnection(m_client);
        }
    }

    void receive(std::vector<TransportEvent>& out) override {
        std::lock_guard lock(global().mutex);
        ISteamNetworkingSockets* s = SteamNetworkingSockets();
        s->RunCallbacks(); // may queue connection events on any transport

        // Connection events first, so a client's Connected precedes its data.
        for (TransportEvent& e : m_events)
            out.push_back(std::move(e));
        m_events.clear();

        SteamNetworkingMessage_t* msgs[64];
        for (;;) {
            int n = 0;
            if (m_server && m_pollGroup != k_HSteamNetPollGroup_Invalid)
                n = s->ReceiveMessagesOnPollGroup(m_pollGroup, msgs, 64);
            else if (!m_server && m_client != k_HSteamNetConnection_Invalid && m_clientConnected)
                n = s->ReceiveMessagesOnConnection(m_client, msgs, 64);
            if (n <= 0)
                break;
            for (int i = 0; i < n; ++i) {
                SteamNetworkingMessage_t* m = msgs[i];
                TransportEvent e;
                e.type = TransportEvent::Type::Data;
                e.connection = m_server ? m->m_conn : kServerConnection;
                e.channel =
                    m->m_idxLane < kLaneCount ? static_cast<Channel>(m->m_idxLane) : Channel::Reliable;
                const auto* bytes = static_cast<const std::byte*>(m->m_pData);
                e.payload.assign(bytes, bytes + m->m_cbSize);
                Stats& st = m_stats[m->m_conn];
                st.bytesReceived += static_cast<u64>(m->m_cbSize);
                ++st.messagesReceived;
                out.push_back(std::move(e));
                m->Release();
            }
        }
    }

    void disconnect(ConnectionId connection) override {
        std::lock_guard lock(global().mutex);
        ISteamNetworkingSockets* s = SteamNetworkingSockets();
        if (m_server) {
            if (m_connections.erase(connection))
                s->CloseConnection(connection, 0, "disconnected by server", true);
        } else if (m_client != k_HSteamNetConnection_Invalid) {
            global().clients.erase(m_client);
            s->CloseConnection(m_client, 0, "disconnected by client", true);
            m_client = k_HSteamNetConnection_Invalid;
            m_clientConnected = false;
        }
    }

    TransportStats stats(ConnectionId connection) const override {
        std::lock_guard lock(global().mutex);
        const HSteamNetConnection conn = m_server ? connection : m_client;
        TransportStats t;
        if (auto it = m_stats.find(conn); it != m_stats.end())
            t = it->second;
        SteamNetConnectionRealTimeStatus_t status{};
        if (SteamNetworkingSockets()->GetConnectionRealTimeStatus(conn, &status, 0, nullptr) == k_EResultOK) {
            t.rttMs = static_cast<f32>(status.m_nPing);
            t.lossPercent = std::clamp((1.0f - status.m_flConnectionQualityLocal) * 100.0f, 0.0f, 100.0f);
        }
        return t;
    }

    // Called from onStatusChanged with the global mutex held.
    void onStatus(const SteamNetConnectionStatusChangedCallback_t& info) {
        ISteamNetworkingSockets* s = SteamNetworkingSockets();
        const HSteamNetConnection conn = info.m_hConn;
        switch (info.m_info.m_eState) {
        case k_ESteamNetworkingConnectionState_Connecting:
            if (m_server && info.m_info.m_hListenSocket == m_listen) {
                if (s->AcceptConnection(conn) != k_EResultOK) {
                    s->CloseConnection(conn, 0, nullptr, false);
                    break;
                }
                s->SetConnectionPollGroup(conn, m_pollGroup);
            }
            break;
        case k_ESteamNetworkingConnectionState_Connected:
            s->ConfigureConnectionLanes(conn, kLaneCount, kLanePriorities, kLaneWeights);
            if (m_server) {
                m_connections[conn] = true;
                m_events.push_back({TransportEvent::Type::Connected, conn, Channel::Reliable, {}});
            } else {
                m_clientConnected = true;
                m_events.push_back(
                    {TransportEvent::Type::Connected, kServerConnection, Channel::Reliable, {}});
            }
            break;
        case k_ESteamNetworkingConnectionState_ClosedByPeer:
        case k_ESteamNetworkingConnectionState_ProblemDetectedLocally:
            DC_LOG_INFO("net: connection {} closed: {}", conn, info.m_info.m_szEndDebug);
            if (m_server) {
                const bool known = m_connections.erase(conn) > 0;
                if (known)
                    m_events.push_back({TransportEvent::Type::Disconnected, conn, Channel::Reliable, {}});
            } else {
                // A client that never connected also gets Disconnected, so callers can stop waiting.
                m_events.push_back(
                    {TransportEvent::Type::Disconnected, kServerConnection, Channel::Reliable, {}});
                global().clients.erase(conn);
                m_client = k_HSteamNetConnection_Invalid;
                m_clientConnected = false;
            }
            s->CloseConnection(conn, 0, nullptr, false);
            break;
        default:
            break;
        }
    }

private:
    using Stats = TransportStats;

    bool m_server;
    HSteamListenSocket m_listen = k_HSteamListenSocket_Invalid;
    HSteamNetPollGroup m_pollGroup = k_HSteamNetPollGroup_Invalid;
    HSteamNetConnection m_client = k_HSteamNetConnection_Invalid;
    bool m_clientConnected = false;
    std::unordered_map<HSteamNetConnection, bool> m_connections; // server: accepted and connected
    std::vector<SteamNetworkingMessage_t*> m_outbox;
    std::vector<int64> m_results;
    std::vector<TransportEvent> m_events;
    std::unordered_map<HSteamNetConnection, Stats> m_stats;
};

void onStatusChanged(SteamNetConnectionStatusChangedCallback_t* info) {
    GnsGlobal& g = global(); // mutex already held: callbacks only run inside RunCallbacks()
    GnsTransport* t = nullptr;
    if (info->m_info.m_hListenSocket != k_HSteamListenSocket_Invalid) {
        if (auto it = g.listeners.find(info->m_info.m_hListenSocket); it != g.listeners.end())
            t = it->second;
    } else if (auto it = g.clients.find(info->m_hConn); it != g.clients.end()) {
        t = it->second;
    }
    if (t)
        t->onStatus(*info);
    else if (info->m_info.m_eState == k_ESteamNetworkingConnectionState_ClosedByPeer ||
             info->m_info.m_eState == k_ESteamNetworkingConnectionState_ProblemDetectedLocally)
        SteamNetworkingSockets()->CloseConnection(info->m_hConn, 0, nullptr, false);
}

} // namespace

std::unique_ptr<Transport> createGnsServer(u16 port) {
    std::lock_guard lock(global().mutex);
    if (!acquireLibrary())
        return nullptr;
    auto t = std::make_unique<GnsTransport>(true);
    if (!t->listen(port))
        return nullptr; // destructor releases the library
    return t;
}

std::unique_ptr<Transport> createGnsClient(const std::string& address) {
    std::lock_guard lock(global().mutex);
    if (!acquireLibrary())
        return nullptr;
    auto t = std::make_unique<GnsTransport>(false);
    std::string text = address;
    if (text.rfind("localhost", 0) == 0)
        text.replace(0, 9, "127.0.0.1");
    SteamNetworkingIPAddr addr;
    addr.Clear();
    if (!addr.ParseString(text.c_str())) {
        DC_LOG_ERROR("net: '{}' is not an IP address (host names are not supported yet)", address);
        return nullptr;
    }
    if (addr.m_port == 0)
        addr.m_port = kDefaultPort;
    if (!t->connect(addr)) {
        DC_LOG_ERROR("net: cannot connect to {}", address);
        return nullptr;
    }
    return t;
}

} // namespace dc::net

#else // !DC_WITH_GNS

namespace dc::net {

std::unique_ptr<Transport> createGnsServer(u16 port) {
    DC_LOG_WARN("net: built without GameNetworkingSockets (DC_WITH_GNS=OFF); cannot listen on port {}", port);
    return nullptr;
}

std::unique_ptr<Transport> createGnsClient(const std::string& address) {
    DC_LOG_WARN("net: built without GameNetworkingSockets (DC_WITH_GNS=OFF); cannot connect to {}", address);
    return nullptr;
}

} // namespace dc::net

#endif
