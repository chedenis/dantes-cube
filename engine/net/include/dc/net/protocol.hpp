#pragma once
// Wire protocol between clients and the authoritative server (frozen).
//
// Every client, including single player and split screen over loopback, sends
// PlayerCommands and receives ServerUpdates; nothing else moves game state.
// Changing a struct here means bumping kProtocolVersion.

#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/coords.hpp"
#include "dc/world/physics.hpp"

namespace dc::net {

inline constexpr u32 kProtocolVersion = 2; // 2: creature fields and health in EntityState
inline constexpr u16 kDefaultPort = 27020;

using PlayerId = u32;       // stable for a session; 0 = invalid
using EntityId = u32;       // 0 = invalid
using Tick = u32;           // server sim tick (30 Hz)
using ConnectionId = u32;   // transport-level peer

inline constexpr PlayerId kInvalidPlayer = 0;
inline constexpr EntityId kInvalidEntity = 0;
inline constexpr ConnectionId kServerConnection = 0; // how a client addresses the server

// Logical lanes. Reliable messages are ordered within a channel; chunk
// streaming has its own lane so a big chunk never delays a block edit.
enum class Channel : u8 { Reliable = 0, Unreliable, Chunks, Count };

// ---- Client -> server -------------------------------------------------------

enum class EditKind : u8 { None = 0, Break, Place };

struct EditRequest {
    EditKind kind = EditKind::None;
    ivec3 target{0};        // the voxel the crosshair hit
    ivec3 normal{0};        // face hit; Place puts the block at target + normal
    world::BlockId block = world::kAir; // block to place
};

struct PlayerCommand {
    PlayerId player = kInvalidPlayer;
    u32 sequence = 0;       // increments every client tick, per player
    world::MoveInput move;  // movement intent and yaw
    f32 pitch = 0.0f;       // radians, for look direction replication
    EditRequest edit;
    u8 selectedSlot = 0;
};

struct ClientHello {
    u32 protocolVersion = kProtocolVersion;
    std::vector<std::string> localPlayerNames; // 1..4 (split screen)
};

// Unreliable; each packet repeats the last few unacknowledged commands per
// player so a lost packet costs nothing.
struct ClientCommands {
    std::vector<PlayerCommand> commands;
};

// ---- Server -> client -------------------------------------------------------

struct ServerWelcome {
    u32 protocolVersion = kProtocolVersion;
    Tick tick = 0;
    u32 tickRateHz = 30;
    u64 worldSeed = 0;
    std::vector<PlayerId> players; // one per ClientHello name, same order
};

// Player: a connected player. Creature: animals and fish (passive or skittish).
// Npc: villagers and other friendly people. Monster: hostile.
enum class EntityKind : u8 { Player = 0, Item, Monster, Creature, Npc };

struct EntityState {
    EntityId id = kInvalidEntity;
    EntityKind kind = EntityKind::Player;
    PlayerId owner = kInvalidPlayer;
    vec3 position{0.0f};
    vec3 velocity{0.0f};
    f32 yaw = 0.0f;
    f32 pitch = 0.0f;
    bool onGround = false;
    bool crouching = false;
    // Creatures (kind Creature, Npc, Monster): which archetype in the shared
    // creature catalog (dc/creatures/catalog.hpp), its colour variant and its
    // animation (creatures::Anim). Players leave these 0.
    u16 archetype = 0;
    u8 variant = 0;
    u8 anim = 0;
    u16 health = 0;     // whole points; players have 20
    u16 maxHealth = 0;
    u8 breath = 255;    // air left underwater, 255 = full (players)
};

struct BlockEdit {
    ivec3 voxel{0};
    world::BlockId block = world::kAir;
    PlayerId cause = kInvalidPlayer;
};

// Lets the client reconcile its prediction: replay commands after lastSequence on top of state.
struct CommandAck {
    PlayerId player = kInvalidPlayer;
    u32 lastSequence = 0;
    world::MoveState state;
};

struct ChunkSnapshot {
    world::ChunkCoord coord;
    std::vector<std::byte> data; // world::encodeChunk()
};

struct ServerUpdate {
    Tick tick = 0;
    std::vector<CommandAck> acks;
    std::vector<EntityState> entities;    // entities in view this tick (full state)
    std::vector<EntityId> despawned;
    std::vector<BlockEdit> edits;         // applied in order
    std::vector<ChunkSnapshot> chunks;    // newly in range
    std::vector<world::ChunkCoord> unloadChunks;
};

struct Disconnect {
    std::string reason;
};

enum class MessageType : u8 {
    ClientHello = 1,
    ServerWelcome,
    ClientCommands,
    ServerUpdate,
    Disconnect,
};

using Message = std::variant<ClientHello, ServerWelcome, ClientCommands, ServerUpdate, Disconnect>;

MessageType messageType(const Message& m);

// Binary encoding: [u8 MessageType][payload]. Little-endian, no padding.
std::vector<std::byte> encodeMessage(const Message& m);
std::optional<Message> decodeMessage(std::span<const std::byte> bytes);

} // namespace dc::net
