// Wire encoding for the client/server protocol (WS8).
//
// Layout: [u8 MessageType][payload]. Every field is written in declaration
// order, little-endian, with no padding: integers at their own width, f32 as
// its IEEE-754 bits, bool as one byte (0 or 1), vectors and strings as a u32
// count followed by the elements. Decoding rejects anything malformed
// (truncated, trailing bytes, bad enum values, counts larger than the bytes
// left), so a hostile peer can never make us allocate more than it sent.

#include "dc/net/protocol.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <type_traits>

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

std::string sanitizeChat(std::string_view text) {
    std::string out;
    out.reserve(std::min<usize>(text.size(), kMaxChatChars));
    for (char ch : text)
        if (ch >= 32 && ch <= 126)
            out.push_back(ch);
    const usize first = out.find_first_not_of(' ');
    if (first == std::string::npos)
        return {};
    out.erase(0, first);
    out.erase(out.find_last_not_of(' ') + 1);
    if (out.size() > kMaxChatChars)
        out.resize(kMaxChatChars);
    return out;
}

namespace {

constexpr u32 kMaxStringBytes = 256;

class Writer {
public:
    explicit Writer(std::vector<std::byte>& out) : m_out(out) {}

    void u8v(u8 v) { m_out.push_back(static_cast<std::byte>(v)); }
    void u16v(u16 v) {
        u8v(static_cast<u8>(v & 0xFFu));
        u8v(static_cast<u8>(v >> 8));
    }
    void u32v(u32 v) {
        for (int i = 0; i < 4; ++i)
            u8v(static_cast<u8>((v >> (8 * i)) & 0xFFu));
    }
    void u64v(u64 v) {
        for (int i = 0; i < 8; ++i)
            u8v(static_cast<u8>((v >> (8 * i)) & 0xFFu));
    }
    void i32v(i32 v) { u32v(static_cast<u32>(v)); }
    void f32v(f32 v) { u32v(std::bit_cast<u32>(v)); }
    void boolv(bool v) { u8v(v ? 1 : 0); }
    void vec2v(vec2 v) {
        f32v(v.x);
        f32v(v.y);
    }
    void vec3v(vec3 v) {
        f32v(v.x);
        f32v(v.y);
        f32v(v.z);
    }
    void ivec3v(ivec3 v) {
        i32v(v.x);
        i32v(v.y);
        i32v(v.z);
    }
    void count(usize n) { u32v(static_cast<u32>(n)); }
    void str(const std::string& s) {
        const usize n = std::min<usize>(s.size(), kMaxStringBytes);
        count(n);
        for (usize i = 0; i < n; ++i)
            u8v(static_cast<u8>(s[i]));
    }
    void bytes(std::span<const std::byte> b) {
        count(b.size());
        m_out.insert(m_out.end(), b.begin(), b.end());
    }

private:
    std::vector<std::byte>& m_out;
};

class Reader {
public:
    explicit Reader(std::span<const std::byte> in) : m_in(in) {}

    bool ok() const { return m_ok; }
    void fail() { m_ok = false; }
    bool atEnd() const { return m_pos == m_in.size(); }
    usize remaining() const { return m_in.size() - m_pos; }

    u8 u8v() {
        if (!need(1))
            return 0;
        return static_cast<u8>(m_in[m_pos++]);
    }
    u16 u16v() {
        const u16 lo = u8v();
        const u16 hi = u8v();
        return static_cast<u16>(lo | (hi << 8));
    }
    u32 u32v() {
        if (!need(4))
            return 0;
        u32 v = 0;
        for (int i = 0; i < 4; ++i)
            v |= static_cast<u32>(m_in[m_pos++]) << (8 * i);
        return v;
    }
    u64 u64v() {
        if (!need(8))
            return 0;
        u64 v = 0;
        for (int i = 0; i < 8; ++i)
            v |= static_cast<u64>(m_in[m_pos++]) << (8 * i);
        return v;
    }
    i32 i32v() { return static_cast<i32>(u32v()); }
    f32 f32v() { return std::bit_cast<f32>(u32v()); }
    bool boolv() {
        const u8 b = u8v();
        if (b > 1)
            m_ok = false;
        return b == 1;
    }
    vec2 vec2v() {
        const f32 x = f32v();
        return {x, f32v()};
    }
    vec3 vec3v() {
        const f32 x = f32v();
        const f32 y = f32v();
        return {x, y, f32v()};
    }
    ivec3 ivec3v() {
        const i32 x = i32v();
        const i32 y = i32v();
        return {x, y, i32v()};
    }
    // Element count, rejected if even minimum-size elements could not fit.
    u32 count(usize minElementBytes) {
        const u32 n = u32v();
        if (m_ok && static_cast<u64>(n) * minElementBytes > remaining())
            m_ok = false;
        return m_ok ? n : 0;
    }
    std::string str() {
        const u32 n = count(1);
        if (n > kMaxStringBytes)
            m_ok = false;
        if (!m_ok)
            return {};
        std::string s(n, '\0');
        for (u32 i = 0; i < n; ++i)
            s[i] = static_cast<char>(m_in[m_pos++]);
        return s;
    }
    std::vector<std::byte> bytes() {
        const u32 n = count(1);
        if (!m_ok)
            return {};
        std::vector<std::byte> b(m_in.begin() + static_cast<std::ptrdiff_t>(m_pos),
                                 m_in.begin() + static_cast<std::ptrdiff_t>(m_pos + n));
        m_pos += n;
        return b;
    }
    template <class E> E enumv(u8 maxValue) {
        const u8 v = u8v();
        if (v > maxValue)
            m_ok = false;
        return static_cast<E>(v);
    }

private:
    bool need(usize n) {
        if (!m_ok || remaining() < n) {
            m_ok = false;
            return false;
        }
        return true;
    }

    std::span<const std::byte> m_in;
    usize m_pos = 0;
    bool m_ok = true;
};

// ---- Fields ---------------------------------------------------------------

void write(Writer& w, const world::MoveInput& m) {
    w.vec2v(m.move);
    w.f32v(m.yaw);
    w.u8v(static_cast<u8>((m.jump ? 1u : 0u) | (m.crouch ? 2u : 0u) | (m.sprint ? 4u : 0u) |
                          (m.fly ? 8u : 0u)));
}
void read(Reader& r, world::MoveInput& m) {
    m.move = r.vec2v();
    m.yaw = r.f32v();
    const u8 flags = r.u8v();
    if (flags > 15)
        r.fail();
    m.jump = (flags & 1u) != 0;
    m.crouch = (flags & 2u) != 0;
    m.sprint = (flags & 4u) != 0;
    m.fly = (flags & 8u) != 0;
}

void write(Writer& w, const world::MoveState& s) {
    w.vec3v(s.position);
    w.vec3v(s.velocity);
    w.u8v(static_cast<u8>((s.onGround ? 1u : 0u) | (s.crouching ? 2u : 0u) | (s.slowFalling ? 4u : 0u)));
    w.f32v(s.speedScale);
    w.f32v(s.jumpScale);
}
void read(Reader& r, world::MoveState& s) {
    s.position = r.vec3v();
    s.velocity = r.vec3v();
    const u8 flags = r.u8v();
    if (flags > 7)
        r.fail();
    s.onGround = (flags & 1u) != 0;
    s.crouching = (flags & 2u) != 0;
    s.slowFalling = (flags & 4u) != 0;
    s.speedScale = r.f32v();
    s.jumpScale = r.f32v();
}

void write(Writer& w, const PlayerCommand& c) {
    w.u32v(c.player);
    w.u32v(c.sequence);
    write(w, c.move);
    w.f32v(c.pitch);
    w.u8v(static_cast<u8>(c.edit.kind));
    w.ivec3v(c.edit.target);
    w.ivec3v(c.edit.normal);
    w.u16v(c.edit.block);
    w.u8v(c.selectedSlot);
    w.u8v(static_cast<u8>((c.attack ? 1u : 0u) | (c.use ? 2u : 0u) | (c.sign.set ? 4u : 0u) |
                          (c.chat.empty() ? 0u : 8u) | (c.wantStats ? 16u : 0u)));
    w.u8v(static_cast<u8>(c.inventory.op));
    w.u16v(c.inventory.recipe);
    w.u8v(c.inventory.times);
    w.u8v(c.inventory.from);
    w.u8v(c.inventory.to);
    w.ivec3v(c.inventory.container);
    w.u16v(c.inventory.item);
    if (c.inventory.op == InventoryOp::OpenTrade) // only trade requests carry the villager
        w.u32v(c.inventory.entity);
    if (c.sign.set) { // only commands that carry sign text pay for it
        w.ivec3v(c.sign.voxel);
        for (const std::string& line : c.sign.lines)
            w.str(line);
    }
    if (!c.chat.empty())
        w.str(c.chat);
}
constexpr usize kPlayerCommandBytes = 4 + 4 + (8 + 4 + 1) + 4 + 1 + 12 + 12 + 2 + 1 + 1 + (1 + 2 + 1 + 1 + 1 + 12 + 2);
void read(Reader& r, PlayerCommand& c) {
    c.player = r.u32v();
    c.sequence = r.u32v();
    read(r, c.move);
    c.pitch = r.f32v();
    c.edit.kind = r.enumv<EditKind>(static_cast<u8>(EditKind::Place));
    c.edit.target = r.ivec3v();
    c.edit.normal = r.ivec3v();
    c.edit.block = r.u16v();
    c.selectedSlot = r.u8v();
    const u8 actions = r.u8v();
    if (actions > 31)
        r.fail();
    c.attack = (actions & 1u) != 0;
    c.use = (actions & 2u) != 0;
    c.sign.set = (actions & 4u) != 0;
    c.wantStats = (actions & 16u) != 0;
    c.inventory.op = r.enumv<InventoryOp>(static_cast<u8>(InventoryOp::CreativeTake));
    c.inventory.recipe = r.u16v();
    c.inventory.times = r.u8v();
    c.inventory.from = r.u8v();
    c.inventory.to = r.u8v();
    c.inventory.container = r.ivec3v();
    c.inventory.item = r.u16v();
    c.inventory.entity = c.inventory.op == InventoryOp::OpenTrade ? r.u32v() : kInvalidEntity;
    if (c.sign.set) {
        c.sign.voxel = r.ivec3v();
        for (std::string& line : c.sign.lines)
            line = r.str();
    }
    if ((actions & 8u) != 0)
        c.chat = r.str();
}

void write(Writer& w, const ChatMessage& m) {
    w.u8v(static_cast<u8>(m.kind));
    w.u32v(m.from);
    w.u32v(m.to);
    w.str(m.fromName);
    w.str(m.text);
}
constexpr usize kChatMessageBytes = 1 + 4 + 4 + 4 + 4;
void read(Reader& r, ChatMessage& m) {
    m.kind = r.enumv<ChatKind>(static_cast<u8>(ChatKind::Error));
    m.from = r.u32v();
    m.to = r.u32v();
    m.fromName = r.str();
    m.text = r.str();
}

void write(Writer& w, const world::SignText& s) {
    w.ivec3v(s.voxel);
    for (const std::string& line : s.lines)
        w.str(line);
}
constexpr usize kSignTextBytes = 12 + 4 * world::kSignLines;
void read(Reader& r, world::SignText& s) {
    s.voxel = r.ivec3v();
    for (std::string& line : s.lines)
        line = r.str();
}

void write(Writer& w, const EntityState& e) {
    w.u32v(e.id);
    w.u8v(static_cast<u8>(e.kind));
    w.u32v(e.owner);
    w.vec3v(e.position);
    w.vec3v(e.velocity);
    w.f32v(e.yaw);
    w.f32v(e.pitch);
    w.u8v(static_cast<u8>((e.onGround ? 1u : 0u) | (e.crouching ? 2u : 0u)));
    w.u16v(e.archetype);
    w.u8v(e.variant);
    w.u8v(e.anim);
    w.u16v(e.health);
    w.u16v(e.maxHealth);
    w.u8v(e.breath);
    w.u16v(e.item);
    w.u16v(e.count);
    w.u32v(e.effects);
    if (e.kind == EntityKind::Player) {
        for (u16 a : e.armor)
            w.u16v(a);
        w.u8v(e.food);
        w.u16v(e.xpLevel);
        w.u8v(e.xpBar);
        w.u16v(e.shield);
        w.u8v(e.blocking ? 1u : 0u);
        w.u8v(e.mode);
    }
    if (e.kind == EntityKind::Creature || e.kind == EntityKind::Npc || e.kind == EntityKind::Monster) {
        w.u8v(e.growth);
        w.u8v(e.creatureFlags);
    }
}
constexpr usize kEntityStateBytes = 4 + 1 + 4 + 12 + 12 + 4 + 4 + 1 + 2 + 1 + 1 + 2 + 2 + 1 + 2 + 2 + 4;
void read(Reader& r, EntityState& e) {
    e.id = r.u32v();
    e.kind = r.enumv<EntityKind>(static_cast<u8>(EntityKind::XpOrb));
    e.owner = r.u32v();
    e.position = r.vec3v();
    e.velocity = r.vec3v();
    e.yaw = r.f32v();
    e.pitch = r.f32v();
    const u8 flags = r.u8v();
    if (flags > 3)
        r.fail();
    e.onGround = (flags & 1u) != 0;
    e.crouching = (flags & 2u) != 0;
    e.archetype = r.u16v();
    e.variant = r.u8v();
    e.anim = r.u8v();
    e.health = r.u16v();
    e.maxHealth = r.u16v();
    e.breath = r.u8v();
    e.item = r.u16v();
    e.count = r.u16v();
    e.effects = r.u32v();
    if (e.kind == EntityKind::Player) {
        for (u16& a : e.armor)
            a = r.u16v();
        e.food = r.u8v();
        e.xpLevel = r.u16v();
        e.xpBar = r.u8v();
        e.shield = r.u16v();
        const u8 blocking = r.u8v();
        if (blocking > 1)
            r.fail();
        e.blocking = blocking != 0;
        e.mode = r.u8v();
        if (e.mode > 2)
            r.fail();
    }
    if (e.kind == EntityKind::Creature || e.kind == EntityKind::Npc || e.kind == EntityKind::Monster) {
        e.growth = r.u8v();
        e.creatureFlags = r.u8v();
    }
}

void write(Writer& w, const BlockEdit& e) {
    w.ivec3v(e.voxel);
    w.u16v(e.block);
    w.u32v(e.cause);
}
constexpr usize kBlockEditBytes = 12 + 2 + 4;
void read(Reader& r, BlockEdit& e) {
    e.voxel = r.ivec3v();
    e.block = r.u16v();
    e.cause = r.u32v();
}

void write(Writer& w, const CommandAck& a) {
    w.u32v(a.player);
    w.u32v(a.lastSequence);
    write(w, a.state);
}
constexpr usize kCommandAckBytes = 4 + 4 + 33;
void read(Reader& r, CommandAck& a) {
    a.player = r.u32v();
    a.lastSequence = r.u32v();
    read(r, a.state);
}

// Enchantments go as a count of used (id, level) pairs, then the pairs.
void write(Writer& w, const SlotState& slot) {
    w.u16v(slot.item);
    w.u16v(slot.count);
    w.u32v(slot.instance);
    w.u16v(slot.wear);
    u8 n = 0;
    while (n < kSlotEnchants && slot.enchants[2u * n + 1u] != 0)
        ++n;
    w.u8v(n);
    for (u32 i = 0; i < 2u * n; ++i)
        w.u8v(slot.enchants[i]);
    w.u8v(slot.repairCost);
}
constexpr usize kSlotStateBytes = 2 + 2 + 4 + 2 + 1 + 1;
void read(Reader& r, SlotState& slot) {
    slot.item = r.u16v();
    slot.count = r.u16v();
    slot.instance = r.u32v();
    slot.wear = r.u16v();
    const u8 n = r.u8v();
    if (n > kSlotEnchants)
        r.fail();
    slot.enchants = {};
    for (u32 i = 0; i < 2u * n && i < slot.enchants.size(); ++i)
        slot.enchants[i] = r.u8v();
    slot.repairCost = r.u8v();
}

void write(Writer& w, const EnchantOfferState& o) {
    w.u8v(o.cost);
    w.u8v(o.enchant);
    w.u8v(o.level);
}
void read(Reader& r, EnchantOfferState& o) {
    o.cost = r.u8v();
    o.enchant = r.u8v();
    o.level = r.u8v();
}

void write(Writer& w, const InventorySnapshot& s) {
    w.u32v(s.player);
    w.count(s.slots.size());
    for (const SlotState& slot : s.slots)
        write(w, slot);
}
constexpr usize kInventorySnapshotBytes = 4 + 4;
void read(Reader& r, InventorySnapshot& s) {
    s.player = r.u32v();
    s.slots.resize(r.count(kSlotStateBytes));
    for (SlotState& slot : s.slots)
        read(r, slot);
}

void write(Writer& w, const ContainerSnapshot& s) {
    w.u32v(s.player);
    w.u8v(static_cast<u8>(s.kind));
    w.ivec3v(s.voxel);
    w.count(s.slots.size());
    for (const SlotState& slot : s.slots)
        write(w, slot);
    w.u8v(s.burn);
    w.u8v(s.cook);
    for (const EnchantOfferState& o : s.enchantOffers)
        write(w, o);
    w.u8v(s.levelCost);
    w.u32v(s.entity);
    w.u16v(s.profession);
    w.count(s.offers.size());
    for (const TradeOfferState& o : s.offers) {
        for (const SlotState* slot : {&o.cost, &o.cost2, &o.result})
            write(w, *slot); // enchantments too (enchanted books)
        w.u8v(o.uses);
        w.u8v(o.maxUses);
    }
}
constexpr usize kContainerSnapshotBytes = 4 + 1 + 12 + 4 + 1 + 1 + 9 + 1 + 4 + 2 + 4;
void read(Reader& r, ContainerSnapshot& s) {
    s.player = r.u32v();
    s.kind = r.enumv<ContainerKind>(static_cast<u8>(ContainerKind::SmithingTable));
    s.voxel = r.ivec3v();
    s.slots.resize(r.count(kSlotStateBytes));
    for (SlotState& slot : s.slots)
        read(r, slot);
    s.burn = r.u8v();
    s.cook = r.u8v();
    for (EnchantOfferState& o : s.enchantOffers)
        read(r, o);
    s.levelCost = r.u8v();
    s.entity = r.u32v();
    s.profession = r.u16v();
    s.offers.resize(r.count(3 * kSlotStateBytes + 2));
    for (TradeOfferState& o : s.offers) {
        for (SlotState* slot : {&o.cost, &o.cost2, &o.result})
            read(r, *slot);
        o.uses = r.u8v();
        o.maxUses = r.u8v();
    }
}

void write(Writer& w, const EffectsSnapshot& s) {
    w.u32v(s.player);
    w.count(s.effects.size());
    for (const EffectInfo& e : s.effects) {
        w.u8v(e.type);
        w.u8v(e.amplifier);
        w.u16v(e.seconds);
    }
}
constexpr usize kEffectsSnapshotBytes = 4 + 4;
void read(Reader& r, EffectsSnapshot& s) {
    s.player = r.u32v();
    s.effects.resize(r.count(4));
    for (EffectInfo& e : s.effects) {
        e.type = r.u8v();
        e.amplifier = r.u8v();
        e.seconds = r.u16v();
    }
}

void write(Writer& w, const ProgressSnapshot& s) {
    w.u32v(s.player);
    w.u8v(static_cast<u8>((s.hasAdvancements ? 1u : 0u) | (s.hasStats ? 2u : 0u)));
    if (s.hasAdvancements) {
        w.count(s.advancements.size());
        for (const std::string& a : s.advancements)
            w.str(a);
    }
    if (s.hasStats) {
        w.count(s.stats.size());
        for (const StatValue& v : s.stats) {
            w.str(v.key);
            w.u64v(v.value);
        }
    }
}
constexpr usize kProgressSnapshotBytes = 4 + 1;
void read(Reader& r, ProgressSnapshot& s) {
    s.player = r.u32v();
    const u8 flags = r.u8v();
    if (flags > 3)
        r.fail();
    s.hasAdvancements = (flags & 1u) != 0;
    s.hasStats = (flags & 2u) != 0;
    if (s.hasAdvancements) {
        s.advancements.resize(r.count(4));
        for (std::string& a : s.advancements)
            a = r.str();
    }
    if (s.hasStats) {
        s.stats.resize(r.count(4 + 8));
        for (StatValue& v : s.stats) {
            v.key = r.str();
            v.value = r.u64v();
        }
    }
}

template <class T> void writeVec(Writer& w, const std::vector<T>& v) {
    w.count(v.size());
    for (const T& x : v)
        write(w, x);
}
template <class T> void readVec(Reader& r, std::vector<T>& v, usize minBytes) {
    const u32 n = r.count(minBytes);
    v.resize(n);
    for (T& x : v) {
        read(r, x);
        if (!r.ok())
            return;
    }
}

// ---- Messages -------------------------------------------------------------

void writeBody(Writer& w, const ClientHello& m) {
    w.u32v(m.protocolVersion);
    w.count(m.localPlayerNames.size());
    for (const std::string& n : m.localPlayerNames)
        w.str(n);
}
bool readBody(Reader& r, ClientHello& m) {
    m.protocolVersion = r.u32v();
    const u32 n = r.count(4);
    m.localPlayerNames.resize(n);
    for (std::string& s : m.localPlayerNames)
        s = r.str();
    return r.ok();
}

void writeBody(Writer& w, const ServerWelcome& m) {
    w.u32v(m.protocolVersion);
    w.u32v(m.tick);
    w.u32v(m.tickRateHz);
    w.u64v(m.worldSeed);
    w.u64v(m.contentHash);
    w.boolv(m.hardcore);
    w.count(m.players.size());
    for (PlayerId p : m.players)
        w.u32v(p);
}
bool readBody(Reader& r, ServerWelcome& m) {
    m.protocolVersion = r.u32v();
    m.tick = r.u32v();
    m.tickRateHz = r.u32v();
    m.worldSeed = r.u64v();
    m.contentHash = r.u64v();
    m.hardcore = r.boolv();
    const u32 n = r.count(4);
    m.players.resize(n);
    for (PlayerId& p : m.players)
        p = r.u32v();
    return r.ok();
}

void writeBody(Writer& w, const ClientCommands& m) {
    writeVec(w, m.commands);
}
bool readBody(Reader& r, ClientCommands& m) {
    readVec(r, m.commands, kPlayerCommandBytes);
    return r.ok();
}

void writeBody(Writer& w, const ServerUpdate& m) {
    w.u32v(m.tick);
    writeVec(w, m.acks);
    writeVec(w, m.entities);
    w.count(m.despawned.size());
    for (EntityId e : m.despawned)
        w.u32v(e);
    writeVec(w, m.edits);
    w.count(m.chunks.size());
    for (const ChunkSnapshot& c : m.chunks) {
        w.ivec3v(c.coord.v);
        w.bytes(c.data);
    }
    w.count(m.unloadChunks.size());
    for (const world::ChunkCoord& c : m.unloadChunks)
        w.ivec3v(c.v);
    writeVec(w, m.inventories);
    writeVec(w, m.containers);
    writeVec(w, m.effects);
    writeVec(w, m.signs);
    writeVec(w, m.chat);
    w.u32v(m.dayClock);
    w.u32v(m.dayLength);
    w.count(m.homes.size());
    for (const PlayerHome& h : m.homes) {
        w.u32v(h.player);
        w.ivec3v(h.position);
        w.boolv(h.bed);
    }
    w.count(m.mapTiles.size());
    for (const world::MapTile& t : m.mapTiles)
        w.bytes(world::encodeMapTile(t));
    writeVec(w, m.progress);
}
bool readBody(Reader& r, ServerUpdate& m) {
    m.tick = r.u32v();
    readVec(r, m.acks, kCommandAckBytes);
    readVec(r, m.entities, kEntityStateBytes);
    m.despawned.resize(r.count(4));
    for (EntityId& e : m.despawned)
        e = r.u32v();
    readVec(r, m.edits, kBlockEditBytes);
    m.chunks.resize(r.count(12 + 4));
    for (ChunkSnapshot& c : m.chunks) {
        c.coord.v = r.ivec3v();
        c.data = r.bytes();
        if (!r.ok())
            return false;
    }
    m.unloadChunks.resize(r.count(12));
    for (world::ChunkCoord& c : m.unloadChunks)
        c.v = r.ivec3v();
    readVec(r, m.inventories, kInventorySnapshotBytes);
    readVec(r, m.containers, kContainerSnapshotBytes);
    readVec(r, m.effects, kEffectsSnapshotBytes);
    readVec(r, m.signs, kSignTextBytes);
    readVec(r, m.chat, kChatMessageBytes);
    m.dayClock = r.u32v();
    m.dayLength = r.u32v();
    m.homes.resize(r.count(4 + 12 + 1));
    for (PlayerHome& h : m.homes) {
        h.player = r.u32v();
        h.position = r.ivec3v();
        h.bed = r.boolv();
    }
    m.mapTiles.resize(r.count(4 + 18));
    for (world::MapTile& t : m.mapTiles) {
        const std::vector<std::byte> data = r.bytes();
        if (!r.ok())
            return false;
        std::optional<world::MapTile> tile = world::decodeMapTile(data);
        if (!tile)
            return false;
        t = *tile;
    }
    readVec(r, m.progress, kProgressSnapshotBytes);
    return r.ok();
}

void writeBody(Writer& w, const Disconnect& m) {
    w.str(m.reason);
}
bool readBody(Reader& r, Disconnect& m) {
    m.reason = r.str();
    return r.ok();
}

template <class T> std::optional<Message> decodeAs(Reader& r) {
    T msg;
    if (!readBody(r, msg) || !r.atEnd())
        return std::nullopt;
    return Message{std::move(msg)};
}

} // namespace

std::vector<std::byte> encodeMessage(const Message& m) {
    std::vector<std::byte> out;
    Writer w(out);
    w.u8v(static_cast<u8>(messageType(m)));
    std::visit([&](const auto& msg) { writeBody(w, msg); }, m);
    return out;
}

std::optional<Message> decodeMessage(std::span<const std::byte> bytes) {
    Reader r(bytes);
    const u8 type = r.u8v();
    if (!r.ok())
        return std::nullopt;
    switch (static_cast<MessageType>(type)) {
    case MessageType::ClientHello:
        return decodeAs<ClientHello>(r);
    case MessageType::ServerWelcome:
        return decodeAs<ServerWelcome>(r);
    case MessageType::ClientCommands:
        return decodeAs<ClientCommands>(r);
    case MessageType::ServerUpdate:
        return decodeAs<ServerUpdate>(r);
    case MessageType::Disconnect:
        return decodeAs<Disconnect>(r);
    }
    return std::nullopt;
}

} // namespace dc::net
