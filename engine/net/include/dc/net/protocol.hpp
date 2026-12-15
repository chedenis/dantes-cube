#pragma once
// Wire protocol between clients and the authoritative server (frozen).
//
// Every client, including single player and split screen over loopback, sends
// PlayerCommands and receives ServerUpdates; nothing else moves game state.
// Changing a struct here means bumping kProtocolVersion.

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/coords.hpp"
#include "dc/world/map.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/signs.hpp"

namespace dc::net {

inline constexpr u32 kProtocolVersion = 18; // 2: items in EntityState, 3: creature fields and health,
                                           // 4: tool wear, held item and swing, attack held,
                                           // 5: use held (bows), projectiles, 6: worn armour,
                                           // 7: sign text, 8: containers (furnaces), 9: food bar,
                                           // 10: chat, 11: day clock, 12: chests, 13: map tiles and homes,
                                           // 14: creature growth and flags (husbandry),
                                           // 15: status effects, shields, brewing stands,
                                           // 16: trading (villager offers),
                                           // 17: experience, enchantments, stations,
                                           // 18: game modes, statistics, advancements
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

// Place with block = kAir uses the held item or the target block instead of
// placing: a hoe tills `target`, an empty bucket scoops the fluid source at
// `target` (the client's ray stops at fluid sources while one is held), a
// filled bucket pours at target + normal, and any item used on a bed lies
// down in it (the bed becomes the player's spawn point).
struct EditRequest {
    EditKind kind = EditKind::None;
    ivec3 target{0};        // the voxel the crosshair hit
    ivec3 normal{0};        // face hit; Place puts the block at target + normal
    world::BlockId block = world::kAir; // block to place
};

// Inventory and crafting. Items and recipes are numbered by the shared content
// file (dc::items::Content); ServerWelcome::contentHash guards against a mismatch.
// MoveCount moves `times` items from `from` onto `to` when `to` is empty or
// holds the same stackable item (splitting stacks, placing one at a time).
//
// Containers (furnaces, chests, barrels): OpenContainer opens the block at
// `container` for this player (within reach); from then on slot numbers from
// kContainerSlotBase up name the open container's slots in MoveSlot,
// MoveCount and Drop, so stacks move between the inventory and the container
// with the same ops. The server closes it when the player walks out of reach
// or the block is broken; CloseContainer closes it from the client.
//
// Trading: OpenTrade opens the trade screen of the villager `entity` (within
// reach and awake); the server answers with a ContainerKind::Trader snapshot
// listing its offers. Trade buys offer `recipe` of the open trader up to
// `times` times (stops early when the price runs out, the offer sells out or
// the goods no longer fit). CloseContainer closes the trade screen too.
// Stations (enchanting table, anvil, grindstone, smithing table) open like
// containers. Their output slot (items::kStationOutput) is a preview: taking
// it with MoveSlot/MoveCount spends the inputs (and levels) on the server.
// Enchant picks offer `to` (0..2) of the open enchanting table.
// CreativeTake (creative mode only): puts `times` of `item` into slot `to`,
// replacing what was there (the creative palette).
enum class InventoryOp : u8 {
    None = 0, Craft, MoveSlot, Drop, MoveCount, OpenContainer, CloseContainer, OpenTrade, Trade, Enchant, CreativeTake
};

inline constexpr u8 kContainerSlotBase = 64;

struct InventoryRequest {
    InventoryOp op = InventoryOp::None;
    u16 recipe = 0;   // Craft: index into the RecipeBook; Trade: index into the open trader's offers
    u8 times = 1;     // Craft, Trade: repeat count (stops early when inputs run out); Drop, MoveCount: how many
    u8 from = 0;      // MoveSlot, Drop: source slot
    u8 to = 0;        // MoveSlot: destination slot (merge or swap); MoveCount: destination
    ivec3 container{0}; // OpenContainer: the container block
    EntityId entity = kInvalidEntity; // OpenTrade: the villager (sent only with OpenTrade)
    u16 item = 0;       // CreativeTake: the item (items::ItemId)
};

// Writes the text of the sign at `voxel` (after placing it, or editing it
// again). The server accepts it within reach on a sign block and sanitizes it
// (world::sanitizeSignLines); all-empty lines clear the text.
struct SignEditRequest {
    bool set = false; // false: no sign edit in this command
    ivec3 voxel{0};
    world::SignLines lines;
};

struct PlayerCommand {
    PlayerId player = kInvalidPlayer;
    u32 sequence = 0;       // increments every client tick, per player
    world::MoveInput move;  // movement intent and yaw
    f32 pitch = 0.0f;       // radians, for look direction replication
    EditRequest edit;       // Place uses the item in the selected hotbar slot
    u8 selectedSlot = 0;    // hotbar slot, 0..8
    // Primary action held this tick (Action::Break: mining, and attacking).
    // The server times hold-to-break with it (SimConfig::checkBreakTime).
    bool attack = false;
    // Secondary action held this tick (Action::Place) while holding a bow:
    // the server draws the bow while it is held and shoots when it is let go.
    // Holding food: the server eats it once held for its FoodStats::eatSeconds
    // (letting go early cancels); a drink (potion) the same with its
    // DrinkStats::seconds, and a glass bottle fills at the water the player
    // looks at. A splash potion is thrown when use is pressed. With nothing
    // else to use, a shield (offhand or held) is raised while use is held.
    bool use = false;
    InventoryRequest inventory;
    SignEditRequest sign;
    // A line typed into chat (empty: none). Starting with '/' it is a command
    // (dc/sim/commands.hpp); otherwise everyone sees it. The server takes at
    // most kMaxChatChars printable characters (sanitizeChat).
    std::string chat;
    // The statistics screen is open: the server answers with this player's
    // statistics (ProgressSnapshot::hasStats) in its next update.
    bool wantStats = false;
};

inline constexpr u32 kMaxChatChars = 256;
// Keeps printable ASCII (32..126), trims surrounding spaces, cuts to kMaxChatChars.
std::string sanitizeChat(std::string_view text);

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

// A chat line from the server. Chat: a player said it (`from`). Emote: /me.
// Whisper: /msg to one player. System: joins, deaths, rule changes.
// Feedback and Error: replies to the recipient's own command.
enum class ChatKind : u8 { Chat = 0, Emote, Whisper, System, Feedback, Error };

struct ChatMessage {
    ChatKind kind = ChatKind::System;
    PlayerId from = kInvalidPlayer; // the speaker; kInvalidPlayer = the server
    PlayerId to = kInvalidPlayer;   // one recipient; kInvalidPlayer = everyone
    std::string fromName;           // the speaker's name as shown
    std::string text;
    bool operator==(const ChatMessage&) const = default;
};

struct ServerWelcome {
    u32 protocolVersion = kProtocolVersion;
    Tick tick = 0;
    u32 tickRateHz = 30;
    u64 worldSeed = 0;
    u64 contentHash = 0;           // items::Content::hash; 0 = no inventories (free placement)
    bool hardcore = false;         // one life: dying makes the player a spectator (hardcore hearts)
    std::vector<PlayerId> players; // one per ClientHello name, same order
};

// Player: a connected player. Creature: animals and fish (passive or skittish).
// Npc: villagers and other friendly people. Monster: hostile.
// Projectile: an arrow in flight or stuck in a block; `item` says what it is,
// yaw/pitch its flight direction (kept once it stops), `owner` who shot it.
// XpOrb: experience lying in the world; `count` is how many points.
enum class EntityKind : u8 { Player = 0, Item, Monster, Creature, Npc, Projectile, XpOrb };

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
    // animation (creatures::Anim). Players leave archetype and variant 0 and
    // use `anim` for the held item: low 7 bits count swings (the server adds
    // one per mining hit or attack; clients play one swing per change), bit 7
    // (kAnimDrawingBow) is set while drawing a bow.
    u16 archetype = 0;
    u8 variant = 0;
    u8 anim = 0;
    u16 health = 0;     // whole points; players have 20
    u16 maxHealth = 0;
    u8 breath = 255;    // air left underwater, 255 = full (players)
    u8 food = 0;        // players: food bar 0..20 (20 when hunger is off); others 0
    u16 xpLevel = 0;    // players: experience level
    u8 xpBar = 0;       // players: progress to the next level, 0..255
    // EntityKind::Item: what is lying there (items::ItemId) and how many.
    // EntityKind::Player: the item in the selected hotbar slot (count unused).
    // EntityKind::Projectile: the ammunition item (arrow).
    u16 item = 0;
    u16 count = 0;
    // EntityKind::Player: worn armour items (items::ItemId; head, chest, legs,
    // feet; 0 = none), so every client draws the gear on the avatar.
    std::array<u16, 4> armor{};
    // Creatures (Creature, Npc, Monster): how grown it is, 0 = newborn .. 255
    // = adult (babies are drawn smaller), and kCreature* flags. A tamed
    // creature's `owner` is its owner's PlayerId while they are connected.
    u8 growth = 255;
    u8 creatureFlags = 0;
    // Status effects active on this entity (players and creatures): bits
    // items::effectBit(items::EffectType). Clients tint, hide invisible
    // avatars and draw effect particles from it.
    u32 effects = 0;
    // EntityKind::Player: the shield in the offhand slot (items::ItemId, 0 =
    // none) and whether it is raised now (blocking).
    u16 shield = 0;
    bool blocking = false;
    // EntityState::Player: world::GameMode. Clients hide spectators (other
    // than themselves) and predict their own movement with it.
    u8 mode = 0;
};

inline constexpr u8 kCreatureTamed = 0x01;   // has an owner (a pet)
inline constexpr u8 kCreatureSitting = 0x02; // a pet told to stay put
inline constexpr u8 kCreatureInLove = 0x04;  // fed breed food, looking for a mate (hearts)
inline constexpr u8 kCreatureSheared = 0x08; // fleece parts hidden until it grows back

inline constexpr u8 kAnimSwingMask = 0x7F;   // player anim: swing counter
inline constexpr u8 kAnimDrawingBow = 0x80;  // player anim: drawing a bow

struct BlockEdit {
    ivec3 voxel{0};
    world::BlockId block = world::kAir;
    PlayerId cause = kInvalidPlayer;
};

// One inventory slot on the wire (mirrors items::ItemStack without depending on it).
inline constexpr u32 kSlotEnchants = 4; // items::kMaxEnchants
struct SlotState {
    u16 item = 0;       // 0 = empty
    u16 count = 0;
    u32 instance = 0;   // unique-gear instance, 0 for stackable items
    u16 wear = 0;       // items::ItemStack::wear
    // items::ItemStack::enchants as (id, level) pairs, and repairCost.
    std::array<u8, 2 * kSlotEnchants> enchants{};
    u8 repairCost = 0;
    bool operator==(const SlotState&) const = default;
};

// A player's whole inventory, sent reliably to its owner whenever it changes.
struct InventorySnapshot {
    PlayerId player = kInvalidPlayer;
    std::vector<SlotState> slots;
};

// Append only.
enum class ContainerKind : u8 {
    None = 0, Furnace, Chest, BrewingStand, Trader, EnchantingTable, Anvil, Grindstone, SmithingTable
};

// One offer on a trader's screen: pay `cost` (and `cost2` when it is not
// empty), get `result`. `uses` counts trades since the last restock; at
// `maxUses` the offer is sold out until the villager restocks.
struct TradeOfferState {
    SlotState cost;
    SlotState cost2;
    SlotState result;
    u8 uses = 0;
    u8 maxUses = 0;
    bool operator==(const TradeOfferState&) const = default;
};

// One enchanting table offer: the level it needs (0 = none) and one
// enchantment it gives (items::EnchantOffer on the wire).
struct EnchantOfferState {
    u8 cost = 0;
    u8 enchant = 0; // items::EnchantId
    u8 level = 0;
    bool operator==(const EnchantOfferState&) const = default;
};

// The container a player has open, sent reliably to its owner when it opens,
// changes or closes (kind None = closed). Furnaces: slots are input, fuel,
// output; burn and cook are the flame and arrow gauges, 0..255. Chest: plain
// storage (chests and barrels), 27 slots, or 54 when two chests stand side by
// side (a double chest: `voxel` is the half that was opened, the lower-x / z
// half's 27 slots come first). Brewing stand: slots are three bottles,
// ingredient, fuel (items::kBrewSlots); burn is the fuel left (brews of
// Content::brewsPerFuel), cook the progress. Trader: no
// slots; `entity` is the villager, `profession` its index in the content's
// professions (items::Content::professions) and `offers` what it sells and buys.
// Enchanting table: slots item, azurite; `enchantOffers` are the three choices.
// Anvil, grindstone, smithing table: slots left, right, output preview;
// `levelCost` is what taking the anvil's output costs (255 = too expensive).
struct ContainerSnapshot {
    PlayerId player = kInvalidPlayer;
    ContainerKind kind = ContainerKind::None;
    ivec3 voxel{0};
    std::vector<SlotState> slots;
    u8 burn = 0;
    u8 cook = 0;
    EntityId entity = kInvalidEntity;
    u16 profession = 0;
    std::vector<TradeOfferState> offers;
    std::array<EnchantOfferState, 3> enchantOffers{}; // enchanting table
    u8 levelCost = 0;                                  // anvil (255 = too expensive)
    bool operator==(const ContainerSnapshot&) const = default;
};

// A local player's status effects with their levels and time left, sent
// reliably to its owner when one starts, ends, changes level, or its whole
// seconds left change (the HUD shows icons and times).
struct EffectInfo {
    u8 type = 0;        // items::EffectType
    u8 amplifier = 0;   // 0 = level I
    u16 seconds = 0;    // whole seconds left (rounded up)
    bool operator==(const EffectInfo&) const = default;
};
struct EffectsSnapshot {
    PlayerId player = kInvalidPlayer;
    std::vector<EffectInfo> effects; // active effects, by type
    bool operator==(const EffectsSnapshot&) const = default;
};

// Statistics and advancements of one player (workstream Q2,
// dc/items/progress.hpp), sent reliably to its owner. Advancements: the whole
// earned list, on joining and whenever it changes. Statistics: every counter,
// only in answer to PlayerCommand::wantStats (at most twice a second).
struct StatValue {
    std::string key;
    u64 value = 0;
    bool operator==(const StatValue&) const = default;
};

struct ProgressSnapshot {
    PlayerId player = kInvalidPlayer;
    bool hasAdvancements = false;
    std::vector<std::string> advancements; // earned, in the order earned
    bool hasStats = false;
    std::vector<StatValue> stats;          // sorted by key
    bool operator==(const ProgressSnapshot&) const = default;
};

// Lets the client reconcile its prediction: replay commands after lastSequence on top of state.
struct CommandAck {
    PlayerId player = kInvalidPlayer;
    u32 lastSequence = 0;
    world::MoveState state;
};

// Where a player respawns and their compass points: the bed they last slept
// in while it is still a bed, else the world spawn (a voxel on the ground).
struct PlayerHome {
    PlayerId player = kInvalidPlayer;
    ivec3 position{0};
    bool bed = false;
    bool operator==(const PlayerHome&) const = default;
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
    std::vector<InventorySnapshot> inventories; // owner's players only, when changed
    std::vector<ContainerSnapshot> containers;  // owner's players only, when changed
    std::vector<EffectsSnapshot> effects;       // owner's players only, when changed
    // Sign text, applied after chunks and edits: every sign in the chunks sent
    // in this update, then text changed this tick in chunks the client already
    // held. All-empty lines = the sign's text is gone (broken or cleared).
    std::vector<world::SignText> signs;
    // Day and night (dc/world/day_cycle.hpp): the server's day clock in ticks
    // and the length of a day in ticks (0 = no cycle: always the fixed
    // afternoon). Sent in every update; clients advance it between updates.
    u32 dayClock = 0;
    u32 dayLength = 0;
    // Chat for this connection's players, in order: broadcasts and lines
    // addressed to one of them. Sent on the reliable channel.
    std::vector<ChatMessage> chat;
    // Homes of this connection's players, when they change (and once after
    // joining). Reliable.
    std::vector<PlayerHome> homes;
    // Map tiles (dc/world/map.hpp) under the chunks this client has, sent when
    // new to it or changed (a newer revision). Reliable.
    std::vector<world::MapTile> mapTiles;
    // Statistics and advancements of this connection's players, when changed or asked for.
    std::vector<ProgressSnapshot> progress;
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
