#pragma once
// The game client (frozen interface): 1-4 local players sharing one replicated
// world. Each frame it turns input into PlayerCommands, predicts its own
// players, applies server updates, schedules meshing for dirty chunks, uploads
// finished meshes and returns one View per local player.

#include <filesystem>
#include <optional>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "dc/core/jobs.hpp"
#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/net/transport.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/renderer.hpp"
#include "dc/world/block.hpp"
#include "dc/world/map.hpp"
#include "dc/world/rules.hpp"
#include "dc/world/signs.hpp"

namespace dc::client {

struct ClientConfig {
    std::vector<std::string> localPlayerNames{"Player 1"}; // 1..4
    f32 viewDistanceSplitScreen = 320.0f;  // metres per view with 2+ players (10 chunks)
    f32 viewDistanceSingle = 512.0f;       // 16 chunks
    u32 maxMeshJobsPerFrame = 32;
    u32 maxUploadsPerFrame = 64;
    // glTF/GLB model drawn for every player (other players always, your own
    // in third person). Empty or unloadable: players are drawn as box models.
    std::filesystem::path avatarModel;
    f32 avatarHeight = 1.8f;           // metres, matches the player's collision height
    f32 avatarYawDegrees = 180.0f;     // turn applied at load; Tripo exports face +Z, players face -Z
    bool startInThirdPerson = false;   // Action::ToggleCamera switches per player
    f32 thirdPersonDistance = 3.5f;    // metres behind the eye, shortened by walls
    // Folder of creature models (game/assets/models/townsfolk: villager
    // variants and animals, see docs/townsfolk.md). Empty, or a file missing:
    // that creature is drawn as its box model.
    std::filesystem::path figureModels;
};

struct ClientDeps {
    const world::BlockRegistry* registry = nullptr;
    render::Renderer* renderer = nullptr;
    JobSystem* jobs = nullptr;
    std::unique_ptr<net::Transport> transport; // loopback or GNS
    // Items and recipes, identical to the server's. Null = free placement from a
    // palette of every block (no inventory).
    const items::Content* content = nullptr;
};

// What the HUD shows for a local player.
struct PlayerStatus {
    u16 health = 0;         // whole points from the server (0 before the first update)
    u16 maxHealth = 0;
    u8 breath = 255;        // 255 = full
    u8 food = 0;            // food bar 0..20 from the server (0 before the first update)
    f32 eating = 0.0f;      // 0..1 progress eating the held food (predicted locally; 0 = not eating)
    f32 hurt = 0.0f;        // 1 right after losing health, fading to 0 (screen flash, heart shake)
    f32 attackReady = 1.0f; // 0 just after a swing .. 1 ready (predicted locally)
    f32 draw = 0.0f;        // bow draw 0..1 (0 = not drawing)
    u16 xpLevel = 0;        // experience level and progress to the next, 0..255 (EntityState)
    u8 xpBar = 0;
    // Status effects with levels and whole seconds left (server copy), and
    // the shield: worn (offhand item id, 0 = none) and raised now.
    std::vector<net::EffectInfo> effects;
    u16 shield = 0;
    bool blocking = false;
    // The creature under the crosshair (within weapon reach + a little), for
    // the Diablo-style name and health bar; archetype 0 = none.
    u16 targetArchetype = 0;
    net::EntityKind targetKind = net::EntityKind::Creature;
    u16 targetHealth = 0;
    u16 targetMaxHealth = 0;
    // Game mode from the server (the HUD hides hearts and food for creative
    // and spectator players), and whether the world is hardcore (hardcore hearts).
    world::GameMode mode = world::GameMode::Survival;
    bool hardcore = false;
    // Where this player respawns and their compass points (net::PlayerHome):
    // their bed, or the world spawn. hasHome is false until the server says.
    bool hasHome = false;
    ivec3 home{0};
    bool homeIsBed = false;
};

// A sign a local player should write on: they just placed it, or used
// (Action::Place, not crouching) one that was already there.
struct SignEdit {
    ivec3 voxel{0};
    world::SignLines lines; // the text it has now
};

// Something a player should hear, raised by the client from its own
// prediction and from changes in the server's updates (no protocol change).
// The game turns it into a sound name (game/client/sound_events.hpp); the
// client itself has no audio dependency.
enum class SoundKind : u8 {
    BlockBreak,     // block: what broke
    BlockPlace,     // block: what was placed
    BlockHit,       // block: being dug, once per dig tick
    Footstep,       // block: what the walker stands on (entity: who walked)
    Land,           // block: landed on, after a fall
    Splash,         // block: the fluid entered
    Swim,           // stroke while swimming (block: the fluid)
    Swing,          // a melee swing or mining swing that hit nothing
    MeleeHit,       // a hit landed on an entity
    BowDraw,        // started drawing a bow
    BowShoot,       // arrow loosed
    ArrowHit,       // an arrow stopped (block: what it hit, air = an entity)
    PlayerHurt,     // a player lost health (local: which local player, or none)
    PlayerDeath,
    CreatureIdle,   // archetype: an ambient call now and then
    CreatureHurt,   // archetype
    CreatureDeath,  // archetype
    ItemPickup,     // an item entity was collected by a local player
    ItemDrop,       // a local player threw an item
    Eat,            // a local player ate
    ContainerOpen,  // block: the container (furnace, chest)
    ContainerClose, // block
    ToolBreak,      // a local player's tool wore out
    Drink,          // a local player drank a potion
    PotionSplash,   // a splash potion broke (position)
    ShieldBlock,    // a raised shield stopped a hit (local: whose)
};

inline constexpr u32 kNoLocalPlayer = ~0u;

struct SoundEvent {
    SoundKind kind = SoundKind::BlockBreak;
    vec3 position{0.0f};            // world position of the source
    u32 local = kNoLocalPlayer;     // the local player who made it, if one did
    world::BlockId block = world::kAir;
    u16 archetype = 0;              // creature archetype (net::EntityState::archetype)
    net::EntityKind entity = net::EntityKind::Player;
};

enum class ClientState : u8 { Connecting, Connected, Disconnected };

class Client : NonCopyable {
public:
    Client(ClientDeps deps, const ClientConfig& config);
    ~Client();

    // inputs: one snapshot per local player (from platform::Window::inputs()).
    // aspect: framebuffer width / height. Returns the views to pass to Renderer::render.
    std::span<const render::View> frame(f32 dt, std::span<const platform::InputSnapshot> inputs, f32 aspect);

    ClientState state() const;
    u32 localPlayerCount() const;

    // Inventory and crafting for local player `local` (0-based). The inventory
    // is the server's latest copy; null before it arrives or without content.
    const net::InventorySnapshot* inventory(u32 local) const;
    u32 selectedSlot(u32 local) const;
    // Queues a craft or slot move; it goes out with that player's next command
    // and the server applies it if the inputs, room and station check out.
    void requestCraft(u32 local, items::RecipeId recipe, u8 times = 1);
    // count 0 moves the whole stack (merge or swap); otherwise up to `count`
    // items go onto an empty or matching slot.
    void requestMoveSlot(u32 local, u8 from, u8 to, u8 count = 0);
    // Throws `count` items from `slot` in front of the player.
    void requestDrop(u32 local, u8 slot, u8 count = 1);
    // Whether a block of `station`'s family (e.g. the workbench) is within
    // `reach` metres of the player's eye in this client's copy of the world,
    // the same test the server makes before a craft. For the recipe book's
    // "needs a workbench nearby" hint; the server still decides.
    bool stationNear(u32 local, world::BlockId station, f32 reach = 4.0f) const;
    // When a local player uses (Place, not crouching) a crafting station, a
    // block that some recipe names as its station other than the furnace and
    // smithing table (those open containers), e.g. the workbench: returns the
    // station's family block once, so the game can open the inventory on that
    // station's recipes. Nothing is placed against it.
    std::optional<world::BlockId> takeStationUse(u32 local);

    // Containers (furnaces, stations). Using (Action::Place) one opens it; slot
    // numbers from net::kContainerSlotBase up in requestMoveSlot and
    // requestDrop name its slots. container() is the server's latest copy,
    // null while none is open.
    const net::ContainerSnapshot* container(u32 local) const;
    void requestOpenContainer(u32 local, ivec3 voxel);
    void requestCloseContainer(u32 local);
    // Enchanting table: takes offer 0..2 of the open table (InventoryOp::Enchant).
    // Stations (anvil, grindstone, smithing table) need nothing more: their
    // output is taken with requestMoveSlot from kContainerSlotBase + 2.
    void requestEnchant(u32 local, u8 offer);

    // Trading. Using (Action::Place) a villager opens its trade screen: then
    // container() has kind Trader with its offers. requestTrade buys offer
    // `offer` up to `times` times; requestCloseContainer closes the screen.
    void requestOpenTrade(u32 local, net::EntityId villager);
    void requestTrade(u32 local, u16 offer, u8 times = 1);

    // Signs. The client draws the text of nearby signs on their boards. When a
    // local player places or uses a sign, takeSignEdit() returns it once so the
    // game can open its text editor; requestSignText() sends the result with
    // that player's next command (the server checks reach and the block).
    std::optional<SignEdit> takeSignEdit(u32 local);
    void requestSignText(u32 local, ivec3 voxel, const world::SignLines& lines);

    // Chat. sendChat queues a line (a '/' command or chat for everyone) to go
    // with that player's next command. takeChat returns the chat lines the
    // server sent that this local player should see (broadcasts and lines
    // addressed to them), oldest first, once.
    void sendChat(u32 local, std::string text);
    std::vector<net::ChatMessage> takeChat(u32 local);

    // Statistics and advancements (workstream Q2). advancements() is the
    // server's list of what this player has earned (empty before it arrives).
    // takeNewAdvancements() returns names earned since the last call, once,
    // for toasts; what was earned before joining is never reported as new.
    // requestStats() asks for fresh statistics with the next command (send it
    // while the statistics screen is open; the client sends at most two a
    // second); stats() is the latest answer, sorted by key.
    std::span<const std::string> advancements(u32 local) const;
    std::vector<std::string> takeNewAdvancements(u32 local);
    void requestStats(u32 local);
    std::span<const net::StatValue> stats(u32 local) const;
    // Creative mode: puts `count` of `item` into inventory slot `slot` (the
    // creative palette). The server ignores it in other modes.
    void requestCreativeTake(u32 local, items::ItemId item, u8 slot, u8 count);

    // Health, breath and combat timers for local player `local`.
    PlayerStatus status(u32 local) const;

    // The world map the server has sent (tiles under chunks this client has
    // held; dc/world/map.hpp), for drawing held maps.
    const world::MapStore& map() const;

    // Sounds raised by the last frame(); valid until the next frame().
    std::span<const SoundEvent> soundEvents() const;
    // Where each local player hears from (their camera), after the last frame().
    struct Ear {
        vec3 position{0.0f};
        vec3 forward{0.0f, 0.0f, -1.0f};
    };
    std::span<const Ear> ears() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dc::client
