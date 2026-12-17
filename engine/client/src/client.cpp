// The game client (WS7): 1-4 local players sharing one replicated world.
//
// Per frame:
//   1. Network: ServerWelcome assigns player ids; ServerUpdates go into the
//      ClientWorld. Server edits and chunk unloads are passed to the mesher.
//   2. Look input turns the cameras every frame. Break/place clicks are applied
//      to the local world at once (predicted) and ride on the next command.
//   3. At the server's tick rate, each player's movement intent becomes a
//      PlayerCommand; the client steps the same world::stepMovement the server
//      runs (prediction) and sends every unacknowledged command.
//   4. Command acks rewind each player to the server's state and replay the
//      commands it has not seen yet (reconciliation); the visible correction
//      is smoothed out over a few frames. Predicted edits the server never
//      confirms are rolled back.
//   5. MeshScheduler meshes dirty chunks (edits immediately, the rest on jobs,
//      nearest first) and uploads them; one View per player is returned.

#include "dc/client/client.hpp"

#include "dc/world/day_cycle.hpp"
#include "dc/world/circuits.hpp"
#include "dc/world/doors.hpp"
#include "dc/world/fluid.hpp"

#include "dc/client/camera.hpp"
#include "dc/core/assert.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"
#include "dc/items/campfire.hpp"
#include "dc/items/hunger.hpp"
#include "dc/items/inventory.hpp"
#include "dc/net/client_world.hpp"
#include "dc/tools/debug_ui.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/shapes.hpp"
#include "armor_view.hpp"
#include "avatar.hpp"
#include "block_effects.hpp"
#include "combat_view.hpp"
#include "figures.hpp"
#include "entity_view.hpp"
#include "climate_tint.hpp"
#include "dc/items/tools.hpp"
#include "held_item.hpp"
#include "item_quads.hpp"
#include "sign_quads.hpp"
#include "sound_tracker.hpp"
#include "mesh_scheduler.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <format>
#include <numbers>
#include <optional>

namespace dc::client {

namespace {

// Under water or in lava the camera sees a short, dense fog of the fluid's
// colour (and nothing beyond it is worth culling for).
void applyMediumFog(render::View& v, const world::World& w) {
    const ivec3 cell = world::voxelAt(v.position);
    if (!w.hasChunk(world::chunkOf(cell)))
        return;
    const world::BlockRegistry& reg = w.registry();
    const world::BlockInfo& info = reg.info(w.getBlock(cell));
    if (info.fluid == world::Fluid::None)
        return;
    const bool sameAbove = reg.info(w.getBlock(cell + ivec3(0, 1, 0))).fluid == info.fluid;
    const f32 surface = static_cast<f32>(world::fluidHeight8(info, sameAbove)) / 8.0f;
    if (v.position.y - static_cast<f32>(cell.y) >= surface)
        return; // eyes above the surface of a partly filled cell
    if (info.fluid == world::Fluid::Water) {
        v.fogColor = vec3(0.02f, 0.10f, 0.20f);
        v.fogDistance = 24.0f;
    } else {
        v.fogColor = vec3(0.80f, 0.22f, 0.02f);
        v.fogDistance = 2.0f;
    }
    v.viewDistance = std::min(v.viewDistance, v.fogDistance + 32.0f);
}

} // namespace
namespace {

constexpr f32 kTargetDistance = 24.0f;    // the HUD names creatures this far under the crosshair
constexpr f32 kReach = 5.0f;              // crosshair pick distance; the server allows 6 m to the block
constexpr f32 kPlaceRepeatSeconds = 0.2f; // holding Place: one block per 0.2 s (Minecraft: 4 ticks)
constexpr usize kMaxResend = 16;          // unacknowledged commands repeated per packet, per player
constexpr u32 kMaxTicksPerFrame = 5;      // after a long hitch, drop time instead of spiralling
constexpr net::Tick kEditTimeoutTicks = 30; // server ticks after the ack before an unconfirmed edit rolls back
constexpr f32 kSnapDistance = 2.0f;       // corrections larger than this snap instead of smoothing
constexpr f32 kSmoothRate = 15.0f;        // 1/s decay of the visual correction

f32 eyeHeight(const world::MoveState& s) {
    const world::PlayerShape shape;
    return s.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
}

struct PredictedEdit {
    net::PlayerId player = net::kInvalidPlayer;
    ivec3 voxel{0};
    world::BlockId before = world::kAir;
    world::BlockId after = world::kAir;
    u32 sequence = 0;       // command that carries it; 0 until sent
    net::Tick ackedAt = 0;  // server tick when its command was acknowledged
};

struct LocalPlayer {
    std::string name;
    net::PlayerId id = net::kInvalidPlayer;
    FirstPersonCamera camera;
    bool hasState = false;       // false until the server has told us where we are
    world::MoveState state;      // predicted, after the latest command
    world::MoveState previous;   // before the latest command (for interpolation)
    vec3 correction{0.0f};       // visual offset left by the last reconciliation
    std::deque<net::PlayerCommand> unacked;
    u32 lastAck = 0;
    std::deque<net::EditRequest> edits; // clicked, waiting for the next command
    std::deque<net::InventoryRequest> inventoryOps; // crafts and slot moves, one per command
    u32 slot = 0;                // index into Impl::hotbar, or hotbar slot 0..8 with inventories
    std::optional<world::RayHit> target;
    platform::InputSnapshot input; // latest snapshot (for movement at tick time)
    bool thirdPerson = false;    // camera behind the avatar (Action::ToggleCamera)
    vec3 feet{0.0f};             // drawn feet position this frame (smoothed prediction)
    vec3 lastFeet{0.0f};
    bool hasLastFeet = false;
    f32 walkPhase = 0.0f;        // radians, for the avatar's steps
    // Survival mining: Break held on one block for its hardness in seconds.
    std::optional<ivec3> mining;
    f32 miningSeconds = 0.0f;
    f32 dustSeconds = 0.0f; // until the next puff of digging dust
    f32 hitSeconds = 0.0f;  // until the next dig tick sound
    bool drawing = false;   // right click held with a bow (PlayerCommand::use)
    bool loosed = false;    // let go since the last command: the next one must say so
    // Holding Place keeps placing blocks (pillaring, bridging): a held press
    // whose block is refused (e.g. into your own body mid-jump) retries every
    // frame, and after each block the next waits kPlaceRepeatSeconds.
    bool placeHeld = false;
    f32 placeCooldown = 0.0f;
    bool eating = false;    // use held on food (PlayerCommand::use; the server eats)
    bool aimsAtCreature = false; // a creature within reach under the crosshair (right click uses it)
    std::optional<SignEdit> signEdit;           // waiting for the game's editor (takeSignEdit)
    std::optional<world::BlockId> stationUse;   // a workbench was used (takeStationUse)
    std::deque<net::SignEditRequest> signOps;   // text to send, one per command
    std::deque<std::string> chatOut;            // typed lines to send, one per command
    std::vector<net::ChatMessage> chatIn;       // received, waiting for takeChat
    // Game mode, statistics and advancements (workstream Q2).
    world::GameMode mode = world::GameMode::Survival; // from our own player entity
    bool flying = false;          // creative flight (double-tap jump)
    f32 sinceJump = 10.0f;        // seconds since jump was last pressed (double tap)
    std::vector<std::string> advancements;    // the server's earned list
    bool hasAdvancements = false;             // the first list (on joining) is never "new"
    std::vector<std::string> newAdvancements; // waiting for takeNewAdvancements
    std::vector<net::StatValue> stats;        // latest answer to wantStats
    bool wantStats = false;
    u32 statsAskedAt = 0;                     // command sequence of the last ask
};

constexpr f32 kWalkPhasePerMetre = 7.0f; // same cadence as creatures::EntityInterpolator
constexpr f32 kCameraWallGap = 0.25f;    // third-person camera keeps this far from walls

} // namespace

struct Client::Impl {
    ClientDeps deps;
    ClientConfig config;
    net::ClientWorld world;
    std::unique_ptr<MeshScheduler> mesher;
    std::vector<LocalPlayer> players;
    std::vector<world::BlockId> hotbar; // placeable blocks, registry order
    world::BlockId waterSource = world::kInvalidBlock; // what a broken waterlogged plant leaves
    world::DoorTable doors;                            // right-click opens and closes them
    world::CircuitTable circuits;                      // levers, buttons and logic blocks react to right-click
    std::vector<PredictedEdit> predicted;
    std::vector<render::View> views;
    std::vector<net::TransportEvent> events;
    std::vector<ivec3> playerVoxels;
    EntityView entityView{deps.registry, deps.content}; // creatures, remote players and items, as boxes
    std::vector<net::PlayerId> localIds;
    std::vector<vec3> cameraPositions;
    Avatar avatar;                                   // ClientConfig::avatarModel, if it loaded
    FigureModels figures;                            // ClientConfig::figureModels (townsfolk, chickens)
    std::vector<render::ModelInstance> avatarInstances;
    f32 avatarTime = 0.0f;
    ClientState state = ClientState::Connecting;
    f64 tickAccum = 0.0;
    f32 tickSeconds = 1.0f / 30.0f;
    u32 sequence = 0;
    bool survival = false; // server runs inventories: place from the hotbar slot's item
    bool hardcore = false; // ServerWelcome::hardcore
    f32 frameDt = 0.0f;
    f64 time = 0.0;        // seconds since start, for item pickups spinning
    std::vector<render::WorldQuad> worldQuads;
    BlockEffects effects;                  // cracks, break chips, digging dust
    CombatView combat;                     // damage numbers, hurt flash, swing/draw prediction, target
    std::vector<vec3> cameraRights;        // scratch: billboards
    std::vector<vec3> cameraEyes;
    SwingTracker swings;                   // held-item swings, local and remote players
    std::vector<EffectView> effectViews;
    struct ChangedVoxel {
        ivec3 voxel;
        world::BlockId before; // in our world before the server update
        bool ours;             // edited by one of this machine's players
    };
    std::vector<ChangedVoxel> changedVoxels; // scratch for applyUpdate
    // Sounds: raised from prediction and from server updates (soundEvents()).
    SoundTracker sounds{*deps.registry, [this](ivec3 v) {
                            const world::World& w = world.world();
                            return w.hasChunk(world::chunkOf(v)) ? w.getBlock(v) : world::kAir;
                        }};
    u32 breakLocal = kNoLocalPlayer;   // the local player whose break BlockEffects reports next
    std::vector<Client::Ear> ears;

    explicit Impl(ClientDeps d, const ClientConfig& c) : deps(std::move(d)), config(c), world(*deps.registry) {}

    // Camera behind the eye along the look direction, pulled in where a wall
    // or the ground would come between it and the player.
    FirstPersonCamera thirdPersonCamera(const LocalPlayer& p) const {
        FirstPersonCamera c = p.camera;
        const vec3 back = -p.camera.forward();
        f32 distance = std::max(config.thirdPersonDistance, 0.5f);
        if (const auto hit = world.world().raycast(dc::world::Ray{p.camera.position, back}, distance + kCameraWallGap))
            distance = std::max(0.3f, hit->distance - kCameraWallGap);
        c.position = p.camera.position + back * distance;
        return c;
    }

    // Views whose camera is inside (or touching) an avatar standing at feet:
    // players who overlap, e.g. at spawn, would otherwise fill each other's
    // screen with the inside of a head. `self` is the owner's own view.
    u32 insideMask(vec3 feet, usize self) const {
        u32 mask = 0;
        for (usize j = 0; j < views.size(); ++j) {
            if (j == self)
                continue;
            const vec3 c = views[j].position;
            const vec2 d = vec2(c.x - feet.x, c.z - feet.z);
            if (glm::dot(d, d) < 0.45f * 0.45f && c.y > feet.y - 0.2f && c.y < feet.y + avatar.height() + 0.2f)
                mask |= 1u << j;
        }
        return mask;
    }

    // Avatar model instances: every local player (hidden in its own view in
    // first person) from its smoothed prediction, every other player from
    // the replicated, interpolated entity.
    // Worn armour to draw this frame, on the avatar poses just built.
    struct ArmorDraw {
        render::ModelInstance pose;
        std::array<u16, 4> worn{};
        u16 shield = 0;
        bool blocking = false;
    };
    std::vector<ArmorDraw> armorDraws;
    void noteArmor(const render::ModelInstance& pose, const std::array<u16, 4>& worn, u16 shield, bool blocking) {
        if (worn != std::array<u16, 4>{} || shield != 0)
            armorDraws.push_back({pose, worn, shield, blocking});
    }
    void appendArmor() {
        if (!deps.content || !avatar.loaded())
            return;
        const u32 all = views.size() >= 32 ? ~0u : (1u << views.size()) - 1u;
        for (const ArmorDraw& a : armorDraws) {
            appendWornArmor(worldQuads, *deps.content, a.worn, a.pose, avatar.height(), all & ~a.pose.hiddenInViews);
            appendShield(worldQuads, *deps.content, a.shield, a.blocking, a.pose, avatar.height(),
                         all & ~a.pose.hiddenInViews);
        }
    }

    void buildAvatars(f32 dt, f32 maxDistance) {
        avatarInstances.clear();
        armorDraws.clear();
        const std::span<const render::ModelInstance> creatureModels = entityView.models();
        if (!avatar.loaded()) {
            deps.renderer->setModelInstances(creatureModels);
            return;
        }
        avatarTime = std::fmod(avatarTime + std::max(dt, 0.0f), 3600.0f);
        const std::span<const PlayerSighting> seen = entityView.players();
        for (usize i = 0; i < players.size(); ++i) {
            const LocalPlayer& p = players[i];
            if (!p.hasState)
                continue;
            AvatarPose pose;
            pose.feet = p.feet;
            pose.yaw = p.camera.yaw;
            pose.horizontalSpeed = glm::length(vec2(p.state.velocity.x, p.state.velocity.z));
            pose.walkPhase = p.walkPhase;
            pose.airborne = !p.state.onGround;
            pose.crouching = p.state.crouching;
            pose.time = avatarTime + static_cast<f32>(i) * 1.3f;
            std::array<u16, 4> armor{};
            u16 shield = 0;
            bool blocking = false;
            for (const PlayerSighting& e : seen)
                if (e.owner == p.id) {
                    pose.hurt = e.hurt;
                    armor = e.armor;
                    shield = e.shield;
                    blocking = e.blocking;
                }
            const u32 hidden = (p.thirdPerson ? 0u : (1u << i)) | insideMask(p.feet, i);
            avatarInstances.push_back(poseAvatar(avatar.model(), pose, avatar.height(), hidden));
            noteArmor(avatarInstances.back(), armor, shield, blocking);
        }
        const f32 max2 = maxDistance * maxDistance;
        for (const PlayerSighting& e : seen) {
            if (e.local)
                continue;
            bool visible = false;
            for (const vec3& c : cameraPositions) {
                const vec3 d = e.position - c;
                visible |= glm::dot(d, d) < max2;
            }
            // Invisible players (status effect) are not drawn at all.
            if (!visible || (e.effects & items::effectBit(items::EffectType::Invisibility)) != 0)
                continue;
            AvatarPose pose;
            pose.feet = e.position;
            pose.yaw = e.yaw;
            pose.horizontalSpeed = glm::length(vec2(e.velocity.x, e.velocity.z));
            pose.walkPhase = e.walkPhase;
            pose.airborne = std::abs(e.velocity.y) > 1.5f;
            pose.hurt = e.hurt;
            pose.time = avatarTime + static_cast<f32>(e.owner % 17u) * 0.7f;
            avatarInstances.push_back(poseAvatar(avatar.model(), pose, avatar.height(), insideMask(e.position, ~0u)));
            noteArmor(avatarInstances.back(), e.armor, e.shield, e.blocking);
        }
        avatarInstances.insert(avatarInstances.end(), creatureModels.begin(), creatureModels.end());
        deps.renderer->setModelInstances(avatarInstances);
    }

    void send(net::Channel ch, const net::Message& m) {
        if (!deps.transport)
            return;
        const std::vector<std::byte> bytes = net::encodeMessage(m);
        deps.transport->send(net::kServerConnection, ch, bytes);
    }

    u32 localOf(const LocalPlayer& p) const { return static_cast<u32>(&p - players.data()); }

    LocalPlayer* findPlayer(net::PlayerId id) {
        for (LocalPlayer& p : players)
            if (p.id == id)
                return &p;
        return nullptr;
    }

    bool solid(ivec3 v) const {
        // Unloaded chunks are solid, exactly as on the server, so prediction agrees with it.
        if (!world.world().hasChunk(world::chunkOf(v)))
            return true;
        return deps.registry->isSolid(world.world().getBlock(v));
    }
    world::Fluid fluid(ivec3 v) const { return world::fluidAt(world.world(), v); }
    // Shaped collision (slabs, stairs, fences, ladders) with the same unloaded = solid rule.
    world::VoxelCollision collision(ivec3 v) const {
        if (!world.world().hasChunk(world::chunkOf(v))) {
            world::VoxelCollision c;
            c.boxes[0] = {vec3(0.0f), vec3(1.0f)};
            c.count = 1;
            return c;
        }
        return world::voxelCollision(world.world(), v);
    }

    void receive();
    void applyUpdate(const net::ServerUpdate& u);
    void reconcile();
    void rollBackUnconfirmedEdits();
    void handleClicks(LocalPlayer& p);
    items::ItemStack heldStack(const LocalPlayer& p) const;
    f32 breakSeconds(const LocalPlayer& p, world::BlockId block) const;
    void appendHeldItems();
    void handleSurvivalClicks(LocalPlayer& p);
    bool useSign(LocalPlayer& p, const world::RayHit& hit);
    bool useDoor(LocalPlayer& p, const world::RayHit& hit);
    bool useCircuit(LocalPlayer& p, const world::RayHit& hit);
    // Stairs, slabs and ladders turn by the view and the clicked face; doors by
    // the view alone; circuit blocks by the view's yaw and pitch (docs/circuits.md).
    world::BlockId placeVariant(const LocalPlayer& p, world::BlockId held, const world::RayHit& hit) const {
        if (circuits.isCircuit(held) && circuits.kind(held) != world::CircuitKind::Door)
            return world::circuitPlacement(circuits, held, p.camera.yaw, p.camera.pitch, hit.normal);
        return world::placementVariant(*deps.registry, held, p.camera.yaw,
                                       doors.isDoor(held) ? ivec3(0, 1, 0) : hit.normal);
    }
    bool placeBlocked(ivec3 at, world::BlockId block) const;
    // Places `held` against the clicked face (prediction + edit); false if refused.
    bool placeBlockAt(LocalPlayer& p, world::BlockId held, const world::RayHit& hit);
    // Place held down since a block press: time to try again (see placeHeld).
    bool placeRepeats(LocalPlayer& p) const;
    world::BlockId heldBlock(const LocalPlayer& p) const;
    // The item in the selected hotbar slot (survival), or null.
    // Use held with food in hand eats it, unless the click is for the block
    // under the crosshair (planting a seed, cooking on a campfire, a furnace
    // or a sign) or the food bar is full.
    bool wantsToEat(const LocalPlayer& p, const items::ItemDesc* held, u8 food) const {
        const bool drink = held && held->isDrinkable() && !held->isSplash();
        if (!held || (!held->isFood() && !drink) || !p.input.isDown(platform::Action::Place))
            return false;
        if (!drink && food >= items::kMaxFood && !held->food.alwaysEdible)
            return false;
        if (p.target) {
            const world::BlockId b = p.target->id;
            if (held->block != world::kInvalidBlock || deps.content->isFurnace(b) || world::isSign(deps.registry->info(b)))
                return false;
            if (deps.content->isCampfire(b) && items::campfireRecipeFor(*deps.content, heldStack(p).item) != items::kNoRecipe)
                return false;
        }
        return true;
    }

    const items::ItemDesc* heldItem(const LocalPlayer& p) const {
        if (!survival || !deps.content)
            return nullptr;
        const net::InventorySnapshot* inv = world.inventory(p.id);
        if (!inv || p.slot >= inv->slots.size())
            return nullptr;
        const u16 item = inv->slots[p.slot].item;
        return deps.content->items.valid(item) ? &deps.content->items.info(item) : nullptr;
    }

    void tick();
};

void Client::Impl::receive() {
    if (!deps.transport)
        return;
    events.clear();
    deps.transport->receive(events);
    for (net::TransportEvent& e : events) {
        switch (e.type) {
        case net::TransportEvent::Type::Connected: {
            net::ClientHello hello;
            for (const LocalPlayer& p : players)
                hello.localPlayerNames.push_back(p.name);
            send(net::Channel::Reliable, hello);
            break;
        }
        case net::TransportEvent::Type::Disconnected:
            if (state != ClientState::Disconnected)
                DC_LOG_INFO("client: disconnected from server");
            state = ClientState::Disconnected;
            break;
        case net::TransportEvent::Type::Data: {
            std::optional<net::Message> msg = net::decodeMessage(e.payload);
            if (!msg) {
                DC_LOG_WARN("client: malformed message from server");
                break;
            }
            if (auto* w = std::get_if<net::ServerWelcome>(&*msg)) {
                if (w->players.size() != players.size()) {
                    DC_LOG_ERROR("client: server gave {} player ids for {} players", w->players.size(),
                                 players.size());
                    state = ClientState::Disconnected;
                    break;
                }
                for (usize i = 0; i < players.size(); ++i)
                    players[i].id = w->players[i];
                std::vector<net::PlayerId> ids;
                for (const LocalPlayer& lp : players)
                    ids.push_back(lp.id);
                combat.setLocalPlayers(ids);
                sounds.setLocalPlayers(ids);
                if (w->contentHash != 0 && (!deps.content || deps.content->hash != w->contentHash)) {
                    DC_LOG_ERROR("client: server item content {:#x} differs from ours {:#x}", w->contentHash,
                                 deps.content ? deps.content->hash : 0);
                    send(net::Channel::Reliable, net::Disconnect{"item content mismatch"});
                    state = ClientState::Disconnected;
                    break;
                }
                survival = w->contentHash != 0;
                hardcore = w->hardcore;
                tickSeconds = 1.0f / static_cast<f32>(std::max(1u, w->tickRateHz));
                sounds.setTickSeconds(tickSeconds);
                sounds.setContent(deps.content);
                state = ClientState::Connected;
                DC_LOG_INFO("client: joined (seed {:#x}, {} Hz)", w->worldSeed, w->tickRateHz);
                // Biome colours follow the world's climate (default generator params, like the game server).
                deps.renderer->setClimateTint(makeClimateTint(worldgen::climateFieldFor(worldgen::Seed{w->worldSeed})));
            } else if (auto* u = std::get_if<net::ServerUpdate>(&*msg)) {
                applyUpdate(*u);
            } else if (auto* d = std::get_if<net::Disconnect>(&*msg)) {
                DC_LOG_INFO("client: server closed the connection: {}", d->reason);
                state = ClientState::Disconnected;
            }
            break;
        }
        }
    }
}

void Client::Impl::applyUpdate(const net::ServerUpdate& u) {
    // Breaks by anyone else (other machines, creatures, the world) get the same
    // chips; our own players' breaks already showed theirs when predicted.
    const world::BlockRegistry& reg = *deps.registry;
    for (const net::BlockEdit& e : u.edits) {
        if (findPlayer(e.cause))
            continue;
        const world::BlockId before = world.world().getBlock(e.voxel);
        // Another player placed a block (into air or a fluid it displaces).
        if (e.cause != net::kInvalidPlayer && (before == world::kAir || world::isPureFluid(reg.info(before))) &&
            e.block != world::kAir && e.block < reg.size() && !world::isPureFluid(reg.info(e.block)))
            sounds.blockEvent(SoundKind::BlockPlace, e.voxel, e.block, kNoLocalPlayer);
        if (before == e.block || !looksLikeBreak(reg, before))
            continue;
        if (!looksLikeBreak(reg, e.block)) // became air or plain water/lava
            effects.blockBroken(reg, e.voxel, before, false);
    }
    // The server's edits are the truth: they replace any prediction for that voxel.
    changedVoxels.clear();
    for (const net::BlockEdit& e : u.edits) {
        std::erase_if(predicted, [&](const PredictedEdit& p) { return p.voxel == e.voxel; });
        changedVoxels.push_back({e.voxel, world.world().getBlock(e.voxel), findPlayer(e.cause) != nullptr});
    }
    for (const world::ChunkCoord& c : u.unloadChunks)
        mesher->chunkRemoved(c);
    // Chat: broadcasts go to every local player, the rest to whom they name.
    for (const net::ChatMessage& m : u.chat)
        for (LocalPlayer& p : players)
            if (m.to == net::kInvalidPlayer || m.to == p.id) {
                p.chatIn.push_back(m);
                if (p.chatIn.size() > 256) // nobody is reading: keep the newest
                    p.chatIn.erase(p.chatIn.begin());
            }
    // Statistics and advancements: the first list is what we had on joining.
    for (const net::ProgressSnapshot& snap : u.progress)
        if (LocalPlayer* p = findPlayer(snap.player)) {
            if (snap.hasAdvancements) {
                if (p->hasAdvancements)
                    for (const std::string& a : snap.advancements)
                        if (std::find(p->advancements.begin(), p->advancements.end(), a) == p->advancements.end())
                            p->newAdvancements.push_back(a);
                p->advancements = snap.advancements;
                p->hasAdvancements = true;
            }
            if (snap.hasStats)
                p->stats = snap.stats;
        }
    for (const net::EntityState& e : u.entities)
        if (e.kind == net::EntityKind::Player)
            if (LocalPlayer* p = findPlayer(e.owner)) {
                p->mode = static_cast<world::GameMode>(std::min<u8>(e.mode, 2));
                if (p->mode == world::GameMode::Survival)
                    p->flying = false;
            }
    combat.observe(u); // before apply: health drops compare against the last update
    world.apply(u);
    sounds.observe(u); // after apply: ground and fluid lookups see this tick's blocks
    // Meshes after the world has the edits. A confirmed prediction changes
    // nothing; only our own players' edits mesh this frame, the rest (flowing
    // water and lava above all) go to jobs so a busy tick never stalls a frame.
    for (const ChangedVoxel& v : changedVoxels)
        mesher->voxelChanged(v.voxel, v.before, v.ours);
    entityView.push(u);
    // Players we have not placed yet take their position from their entity.
    for (const net::EntityState& e : u.entities)
        if (LocalPlayer* p = findPlayer(e.owner); p && !p->hasState && e.kind == net::EntityKind::Player) {
            p->state.position = e.position;
            p->state.velocity = e.velocity;
            p->state.onGround = e.onGround;
            p->state.crouching = e.crouching;
            p->previous = p->state;
            p->hasState = true;
        }
}

void Client::Impl::reconcile() {
    const world::CollisionQuery solidFn = [this](ivec3 v) { return collision(v); };
    const world::FluidQuery fluidFn = [this](ivec3 v) { return fluid(v); };
    for (LocalPlayer& p : players) {
        const std::optional<net::CommandAck> ack = world.latestAck(p.id);
        if (!ack || ack->lastSequence <= p.lastAck)
            continue;
        p.lastAck = ack->lastSequence;
        while (!p.unacked.empty() && p.unacked.front().sequence <= ack->lastSequence)
            p.unacked.pop_front();
        for (PredictedEdit& e : predicted)
            if (e.player == p.id && e.sequence != 0 && e.sequence <= ack->lastSequence && e.ackedAt == 0)
                e.ackedAt = std::max<net::Tick>(1, world.lastServerTick());

        // Rewind to the server's state and replay what it has not applied yet.
        world::MoveState s = ack->state;
        for (const net::PlayerCommand& c : p.unacked)
            s = world::stepMovement(s, c.move, solidFn, fluidFn, tickSeconds);
        if (!p.hasState) {
            p.state = p.previous = s;
            p.hasState = true;
            continue;
        }
        const vec3 error = p.state.position - s.position;
        const f32 len = glm::length(error);
        if (len > kSnapDistance)
            p.correction = vec3(0.0f);
        else if (len > 1e-4f)
            p.correction += error;
        p.previous.position -= error; // keep interpolation continuous
        p.state = s;
    }
}

void Client::Impl::rollBackUnconfirmedEdits() {
    const net::Tick now = world.lastServerTick();
    std::erase_if(predicted, [&](const PredictedEdit& e) {
        if (e.ackedAt == 0 || now < e.ackedAt + kEditTimeoutTicks)
            return false;
        // The server applied the command but never sent this edit: it was rejected.
        world::World& w = world.world();
        if (w.getBlock(e.voxel) == e.after) {
            w.setBlock(e.voxel, e.before);
            mesher->voxelEdited(e.voxel);
        }
        return true;
    });
}

// The item in every player's hand: our own in first person (in our view only)
// and in the avatar's hand where others see it; remote players from their
// replicated held item and swing counter.
void Client::Impl::appendHeldItems() {
    DC_PROFILE_ZONE();
    swings.update(frameDt);
    const world::BlockRegistry& reg = *deps.registry;
    const f32 height = avatar.loaded() ? avatar.height() : 1.8f;
    const u32 all = views.size() >= 32 ? ~0u : (1u << views.size()) - 1u;
    for (usize i = 0; i < players.size() && i < views.size(); ++i) {
        const LocalPlayer& p = players[i];
        if (!p.hasState)
            continue;
        HeldThing thing;
        if (survival)
            thing.item = heldStack(p).item;
        else if (p.slot < hotbar.size())
            thing.block = hotbar[p.slot];
        if (thing.empty())
            continue;
        const bool isBlock = thing.item == items::kNoItem ||
                             (deps.content && deps.content->items.info(thing.item).block != world::kInvalidBlock);
        const f32 swing = swings.progress(p.id);
        const u32 own = 1u << i;
        if (!p.thirdPerson) {
            const f32 walk = std::clamp(glm::length(vec2(p.state.velocity.x, p.state.velocity.z)) / 4.3f, 0.0f, 1.0f);
            const f32 draw = combat.status(static_cast<u32>(i)).draw;
            const mat4 m = draw > 0.0f
                               ? firstPersonBowTransform(p.camera.position, p.camera.yaw, p.camera.pitch, draw)
                               : firstPersonHeldTransform(p.camera.position, p.camera.yaw, p.camera.pitch, swing,
                                                          p.walkPhase, p.state.onGround ? walk : 0.0f, isBlock);
            appendHeldItem(worldQuads, deps.content, reg, thing, m, isBlock ? 0.34f : 0.40f, own);
        }
        const u32 others = (p.thirdPerson ? all : all & ~own) & ~insideMask(p.feet, i);
        if (others != 0 && avatar.loaded())
            appendHeldItem(worldQuads, deps.content, reg, thing,
                           thirdPersonHeldTransform(p.feet, p.camera.yaw, height, swing, isBlock), 0.8f * height / 1.8f,
                           others);
    }
    if (!avatar.loaded() || !deps.content)
        return; // box players hold nothing; creative servers send no held items
    for (const PlayerSighting& e : entityView.players()) {
        if (e.local)
            continue;
        swings.observe(e.owner, e.anim);
        if (e.item == items::kNoItem || !deps.content->items.valid(e.item))
            continue;
        bool near = false;
        for (const vec3& c : cameraPositions) {
            const vec3 d = e.position - c;
            near |= glm::dot(d, d) < 48.0f * 48.0f;
        }
        if (!near)
            continue;
        const bool isBlock = deps.content->items.info(e.item).block != world::kInvalidBlock;
        HeldThing thing;
        thing.item = e.item;
        appendHeldItem(worldQuads, deps.content, reg, thing,
                       thirdPersonHeldTransform(e.position, e.yaw, height, swings.progress(e.owner), isBlock),
                       0.8f * height / 1.8f, all & ~insideMask(e.position, ~usize{0}));
    }
}

// Place on a door (not crouching) opens or closes it; the server sends the
// other half. The clicked half turns at once.
bool Client::Impl::useDoor(LocalPlayer& p, const world::RayHit& hit) {
    if (p.input.isDown(platform::Action::Crouch) || !doors.isDoor(hit.id))
        return false;
    const world::BlockId now = doors.toggled(hit.id);
    p.edits.push_back({net::EditKind::Place, hit.block, hit.normal, world::kAir});
    predicted.push_back({p.id, hit.block, hit.id, now, 0, 0});
    world::World& w = world.world();
    w.setBlock(hit.block, now);
    mesher->voxelEdited(hit.block);
    sounds.blockEvent(SoundKind::BlockPlace, hit.block, now, localOf(p));
    swings.start(p.id, true);
    return true;
}

// Place on a lever, button or logic block (not crouching) throws the lever,
// presses the button or switches the logic block to its next mode. The
// clicked block changes at once; the server sends what its power does.
bool Client::Impl::useCircuit(LocalPlayer& p, const world::RayHit& hit) {
    if (p.input.isDown(platform::Action::Crouch) || !circuits.isCircuit(hit.id))
        return false;
    world::CircuitPart part = circuits.part(hit.id);
    world::BlockId now = world::kInvalidBlock;
    if (part.kind == world::CircuitKind::Lever)
        now = circuits.withOn(hit.id, !part.on);
    else if (part.kind == world::CircuitKind::Button && !part.on)
        now = circuits.withOn(hit.id, true);
    else if (part.kind == world::CircuitKind::Logic) {
        part.op = world::nextLogicOp(part.op);
        part.on = false;
        now = circuits.find(part);
    }
    if (now == world::kInvalidBlock)
        return false;
    p.edits.push_back({net::EditKind::Place, hit.block, hit.normal, world::kAir});
    predicted.push_back({p.id, hit.block, hit.id, now, 0, 0});
    world::World& w = world.world();
    w.setBlock(hit.block, now);
    mesher->voxelEdited(hit.block);
    sounds.blockEvent(SoundKind::BlockPlace, hit.block, now, localOf(p));
    swings.start(p.id, true);
    return true;
}

// Place on a sign (not crouching) opens its editor instead of placing against it.
bool Client::Impl::useSign(LocalPlayer& p, const world::RayHit& hit) {
    if (p.input.isDown(platform::Action::Crouch) || hit.id >= deps.registry->size() ||
        !world::isSign(deps.registry->info(hit.id)))
        return false;
    const world::SignLines* lines = world.signs().find(hit.block);
    p.signEdit = SignEdit{hit.block, lines ? *lines : world::SignLines{}};
    return true;
}

void Client::Impl::handleClicks(LocalPlayer& p) {
    const platform::InputSnapshot& in = p.input;
    p.placeCooldown = std::max(p.placeCooldown - frameDt, 0.0f);
    if (!in.isDown(platform::Action::Place) || in.wasPressed(platform::Action::Place))
        p.placeHeld = false; // a new press decides afresh what it does
    if (!in.connected || !p.hasState)
        return;
    if (p.mode == world::GameMode::Spectator) { // spectators only watch
        p.mining.reset();
        return;
    }
    if (survival) {
        handleSurvivalClicks(p);
        return;
    }
    if (in.wasPressed(platform::Action::NextItem) && !hotbar.empty())
        p.slot = (p.slot + 1) % static_cast<u32>(hotbar.size());
    if (in.wasPressed(platform::Action::PrevItem) && !hotbar.empty())
        p.slot = (p.slot + static_cast<u32>(hotbar.size()) - 1) % static_cast<u32>(hotbar.size());
    for (u32 i = 0; i < 9 && i < hotbar.size(); ++i)
        if (in.wasPressed(static_cast<platform::Action>(static_cast<u32>(platform::Action::Hotbar1) + i)))
            p.slot = i;
    if (in.wasPressed(platform::Action::PickBlock) && p.target) {
        auto it = std::find(hotbar.begin(), hotbar.end(), deps.registry->info(p.target->id).family);
        if (it != hotbar.end())
            p.slot = static_cast<u32>(it - hotbar.begin());
    }
    if (!p.target)
        return;
    const world::RayHit& hit = *p.target;
    world::World& w = world.world();
    const world::BlockRegistry& reg = *deps.registry;

    if (in.wasPressed(platform::Action::Break)) {
        swings.start(p.id, true);
        if (hit.id == world::kAir || reg.info(hit.id).hardness < 0.0f)
            return;
        p.edits.push_back({net::EditKind::Break, hit.block, hit.normal, world::kAir});
        // Waterlogged plants leave water, exactly as the server does.
        const world::BlockId left =
            reg.info(hit.id).fluid == world::Fluid::Water && waterSource != world::kInvalidBlock ? waterSource
                                                                                                 : world::kAir;
        predicted.push_back({p.id, hit.block, hit.id, left, 0, 0});
        w.setBlock(hit.block, left);
        mesher->voxelEdited(hit.block);
        breakLocal = localOf(p);
        effects.blockBroken(reg, hit.block, hit.id, true);
        breakLocal = kNoLocalPlayer;
    } else if (in.wasPressed(platform::Action::Place) && (useSign(p, hit) || useDoor(p, hit) || useCircuit(p, hit))) {
        return;
    } else if ((in.wasPressed(platform::Action::Place) || placeRepeats(p)) && !hotbar.empty()) {
        p.placeHeld = true;
        placeBlockAt(p, hotbar[p.slot], hit);
    }
}

bool Client::Impl::placeRepeats(LocalPlayer& p) const {
    if (!p.input.isDown(platform::Action::Place))
        p.placeHeld = false;
    return p.placeHeld && p.placeCooldown <= 0.0f && !p.signEdit;
}

bool Client::Impl::placeBlockAt(LocalPlayer& p, world::BlockId held, const world::RayHit& hit) {
    world::World& w = world.world();
    // Predict the orientation the server picks for stairs, slabs and ladders.
    const world::BlockId block = placeVariant(p, held, hit);
    const ivec3 at = hit.block + hit.normal;
    if (block == world::kInvalidBlock || placeBlocked(at, block))
        return false;
    p.edits.push_back({net::EditKind::Place, hit.block, hit.normal, held});
    predicted.push_back({p.id, at, w.getBlock(at), block, 0, 0}); // air, or a fluid it displaces
    w.setBlock(at, block);
    mesher->voxelEdited(at);
    sounds.blockEvent(SoundKind::BlockPlace, at, block, localOf(p));
    p.placeCooldown = kPlaceRepeatSeconds;
    if (world::isSign(deps.registry->info(block))) {
        p.signEdit = SignEdit{at, {}}; // a new sign: write on it straight away
        p.placeHeld = false;
    }
    return true;
}

bool Client::Impl::placeBlocked(ivec3 at, world::BlockId block) const {
    const world::World& w = world.world();
    if (!w.hasChunk(world::chunkOf(at)))
        return true;
    // A door stands on solid ground with room for its top half (as on the server).
    if (const std::optional<world::DoorPart> door = doors.part(block); door && !door->top) {
        const ivec3 below = at - ivec3(0, 1, 0);
        if (!w.hasChunk(world::chunkOf(below)) || !deps.registry->isSolid(w.getBlock(below)) ||
            placeBlocked(at + ivec3(0, 1, 0), doors.partner(block)))
            return true;
    }
    // Wires, levers, buttons and plates lie on a solid block (as on the server).
    if (world::circuitNeedsFloor(circuits.kind(block))) {
        const ivec3 below = at - ivec3(0, 1, 0);
        if (!w.hasChunk(world::chunkOf(below)) || !deps.registry->isSolid(w.getBlock(below)))
            return true;
    }
    // Blocks go into air or displace water / lava, as on the server.
    const world::BlockId there = w.getBlock(at);
    if (there != world::kAir && !world::isPureFluid(deps.registry->info(there)))
        return true;
    if (deps.registry->isSolid(block)) {
        // Same rule as the server: never place into a player.
        for (const LocalPlayer& other : players)
            if (other.hasState && world::overlapsVoxel(world::playerBounds(other.state), at))
                return true;
        for (const net::EntityState& e : world.entities()) {
            if (e.kind != net::EntityKind::Player || e.mode == static_cast<u8>(world::GameMode::Spectator))
                continue;
            bool local = false;
            for (const LocalPlayer& lp : players)
                local = local || lp.id == e.owner;
            if (local)
                continue;
            world::MoveState s;
            s.position = e.position;
            s.crouching = e.crouching;
            if (world::overlapsVoxel(world::playerBounds(s), at))
                return true;
        }
    }
    return false;
}

items::ItemStack Client::Impl::heldStack(const LocalPlayer& p) const {
    const net::InventorySnapshot* inv = world.inventory(p.id);
    if (!inv || p.slot >= inv->slots.size() || !deps.content)
        return {};
    const net::SlotState& s = inv->slots[p.slot];
    if (s.count == 0 || !deps.content->items.valid(s.item))
        return {};
    return {s.item, s.count, s.instance, s.wear};
}

f32 Client::Impl::breakSeconds(const LocalPlayer& p, world::BlockId block) const {
    if (p.mode == world::GameMode::Creative)
        return 0.0f; // creative breaks at once (the server agrees)
    if (!deps.content)
        return deps.registry->info(block).hardness;
    return items::breakSeconds(*deps.content, *deps.registry, block, heldStack(p));
}

world::BlockId Client::Impl::heldBlock(const LocalPlayer& p) const {
    const net::InventorySnapshot* inv = world.inventory(p.id);
    if (!inv || p.slot >= inv->slots.size() || !deps.content)
        return world::kInvalidBlock;
    const net::SlotState& slot = inv->slots[p.slot];
    if (slot.count == 0 || !deps.content->items.valid(slot.item))
        return world::kInvalidBlock;
    return deps.content->items.info(slot.item).block;
}

// With inventories: the hotbar is the first 9 slots, breaking needs nothing and
// placing uses the selected slot's block. Counts are not predicted; the
// server's inventory snapshot follows within a tick.
void Client::Impl::handleSurvivalClicks(LocalPlayer& p) {
    const platform::InputSnapshot& in = p.input;
    constexpr u32 kSlots = items::kHotbarSlots;
    if (in.wasPressed(platform::Action::NextItem))
        p.slot = (p.slot + 1) % kSlots;
    if (in.wasPressed(platform::Action::PrevItem))
        p.slot = (p.slot + kSlots - 1) % kSlots;
    for (u32 i = 0; i < kSlots; ++i)
        if (in.wasPressed(static_cast<platform::Action>(static_cast<u32>(platform::Action::Hotbar1) + i)))
            p.slot = i;
    if (in.wasPressed(platform::Action::PickBlock) && p.target && deps.content) {
        const items::ItemId want = deps.content->items.itemForBlock(deps.content->familyOf(p.target->id));
        bool found = false;
        if (const net::InventorySnapshot* inv = world.inventory(p.id))
            for (u32 i = 0; i < kSlots && i < inv->slots.size(); ++i)
                if (want != items::kNoItem && inv->slots[i].item == want && inv->slots[i].count > 0) {
                    p.slot = i;
                    found = true;
                    break;
                }
        // Creative: pick block conjures a stack of it into the selected slot.
        if (!found && want != items::kNoItem && p.mode == world::GameMode::Creative) {
            net::InventoryRequest r;
            r.op = net::InventoryOp::CreativeTake;
            r.item = want;
            r.to = static_cast<u8>(p.slot);
            r.times = static_cast<u8>(std::min<u32>(deps.content->items.maxStack(want), 255));
            p.inventoryOps.push_back(r);
        }
    }
    // Use (right click / RT) with armour or a shield in hand puts it on,
    // swapping out whatever was worn in that slot.
    if (in.wasPressed(platform::Action::Place) && deps.content) {
        const items::ItemStack held = heldStack(p);
        if (!held.empty() && deps.content->items.valid(held.item)) {
            const items::ItemDesc& d = deps.content->items.info(held.item);
            const u32 wear = d.isShield() ? items::kOffhandSlot : items::armorSlot(d.armor.slot); // a shield goes in the offhand
            if (wear < items::kTotalSlots) {
                p.inventoryOps.push_back({net::InventoryOp::MoveSlot, 0, 1, static_cast<u8>(p.slot), static_cast<u8>(wear)});
                return;
            }
        }
    }
    if (!p.target || !in.isDown(platform::Action::Break)) {
        p.mining.reset();
        p.miningSeconds = 0.0f;
    }
    if (in.isDown(platform::Action::Break) && p.target)
        swings.start(p.id); // mining: keeps swinging while held, like the server's counter
                            // (attacks swing at the weapon's own pace: CombatView)
    // An empty bucket scoops the water or lava source under the crosshair (the
    // normal ray passes through fluids); the server sends the change back.
    if (in.wasPressed(platform::Action::Place) && deps.content && deps.content->emptyBucket != items::kNoItem &&
        heldStack(p).item == deps.content->emptyBucket) {
        const world::World& cw = world.world();
        const world::BlockRegistry& reg = *deps.registry;
        const auto hit = world::raycastVoxels(
            p.camera.crosshairRay(), kReach,
            [&](ivec3 v) {
                const world::BlockInfo& info = reg.info(cw.getBlock(v));
                return cw.getBlock(v) != world::kAir && (!world::isPureFluid(info) || info.fluidSource);
            },
            [&](ivec3 v) { return cw.getBlock(v); });
        if (hit && reg.info(hit->id).fluidSource && world::isPureFluid(reg.info(hit->id))) {
            p.edits.push_back({net::EditKind::Place, hit->block, hit->normal, world::kAir});
            swings.start(p.id, true);
            return;
        }
    }
    if (!p.target)
        return;
    const world::RayHit& hit = *p.target;
    world::World& w = world.world();
    if (in.isDown(platform::Action::Break)) {
        // Hold to break: hardness in seconds by hand, shortened by the right
        // tool, longer when the block needs a better one (items::breakSeconds,
        // which the server checks too). Looking away starts over.
        const f32 hardness = breakSeconds(p, hit.id);
        if (hit.id == world::kAir || hardness < 0.0f)
            return;
        if (p.mining != hit.block) {
            p.mining = hit.block;
            p.miningSeconds = 0.0f;
            p.dustSeconds = 0.0f;
            p.hitSeconds = 0.0f;
        }
        p.miningSeconds += frameDt;
        p.dustSeconds -= frameDt;
        if (p.dustSeconds <= 0.0f) {
            effects.dust(*deps.registry, hit.block, hit.normal, hit.id, 2);
            p.dustSeconds = 0.09f;
        }
        if (p.miningSeconds < hardness) {
            p.hitSeconds -= frameDt;
            if (p.hitSeconds <= 0.0f) { // one dig tick sound every kDigTickSeconds, the first at once
                p.hitSeconds += SoundTracker::kDigTickSeconds;
                p.hitSeconds = std::max(p.hitSeconds, 0.0f);
                sounds.blockEvent(SoundKind::BlockHit, hit.block, hit.id, localOf(p));
            }
            return;
        }
        p.mining.reset();
        p.miningSeconds = 0.0f;
        p.edits.push_back({net::EditKind::Break, hit.block, hit.normal, world::kAir});
        // Waterlogged plants leave water, exactly as the server does.
        const world::BlockId left =
            deps.registry->info(hit.id).fluid == world::Fluid::Water && waterSource != world::kInvalidBlock
                ? waterSource
                : world::kAir;
        predicted.push_back({p.id, hit.block, hit.id, left, 0, 0});
        w.setBlock(hit.block, left);
        mesher->voxelEdited(hit.block);
        breakLocal = localOf(p);
        effects.blockBroken(*deps.registry, hit.block, hit.id, true);
        breakLocal = kNoLocalPlayer;
    } else if (in.wasPressed(platform::Action::Place) && (useSign(p, hit) || useDoor(p, hit) || useCircuit(p, hit))) {
        return;
    } else if (in.wasPressed(platform::Action::Place)) {
        // Raw food goes onto a campfire (the server cooks it and pops it off).
        if (deps.content && deps.content->isCampfire(hit.id)) {
            const items::ItemStack food = heldStack(p);
            if (!food.empty() && items::campfireRecipeFor(*deps.content, food.item) != items::kNoRecipe) {
                p.edits.push_back({net::EditKind::Place, hit.block, hit.normal, world::kAir});
                predicted.push_back({p.id, hit.block, hit.id, hit.id, 0, 0}); // the block stays as it is
                swings.start(p.id, true);
                return;
            }
        }
        // Using a furnace, chest, barrel or station (enchanting table, anvil,
        // grindstone, smithing table) opens it; using a bed lies down in
        // it (crouch to place a block against any of them instead).
        if (deps.content && deps.content->isBed(hit.id) && !in.isDown(platform::Action::Crouch)) {
            p.edits.push_back({net::EditKind::Place, hit.block, hit.normal, world::kAir});
            return;
        }
        if (deps.content && (deps.content->isFurnace(hit.id) || deps.content->isStorage(hit.id) ||
                             deps.content->isEnchantingTable(hit.id) || deps.content->isAnvil(hit.id) ||
                             deps.content->isGrindstone(hit.id) || deps.content->isSmithingTable(hit.id)) &&
            !in.isDown(platform::Action::Crouch)) {
            net::InventoryRequest open;
            open.op = net::InventoryOp::OpenContainer;
            open.container = hit.block;
            p.inventoryOps.push_back(open);
            return;
        }
        // Using a crafting station (the workbench) opens its recipes.
        if (deps.content && !in.isDown(platform::Action::Crouch)) {
            const world::BlockId family = deps.content->familyOf(hit.id);
            for (const items::Recipe& r : deps.content->recipes.all())
                if (r.stationBlock == family && !r.smelting && !r.smithing) {
                    p.stationUse = family;
                    swings.start(p.id, true);
                    return;
                }
        }
        const items::ItemStack stack = heldStack(p);
        // A full bucket pours its source in front of the clicked face (the
        // server sends the new fluid back).
        if (deps.content && stack.item != items::kNoItem &&
            (stack.item == deps.content->waterBucket || stack.item == deps.content->lavaBucket)) {
            if (!placeBlocked(hit.block + hit.normal, world::kAir))
                p.edits.push_back({net::EditKind::Place, hit.block, hit.normal, world::kAir});
            swings.start(p.id, true);
            return;
        }
        // A hoe turns dirt and grass into farmland (from the top).
        if (const items::ToolStats* tool = deps.content ? items::toolOf(*deps.content, stack) : nullptr;
            tool && tool->type == items::ToolType::Hoe) {
            const world::BlockId tilled = deps.content->tilledFrom(hit.id);
            const ivec3 above = hit.block + ivec3(0, 1, 0);
            if (tilled == world::kInvalidBlock || hit.normal != ivec3(0, 1, 0) || w.getBlock(above) != world::kAir)
                return;
            p.edits.push_back({net::EditKind::Place, hit.block, hit.normal, world::kAir});
            predicted.push_back({p.id, hit.block, hit.id, tilled, 0, 0});
            w.setBlock(hit.block, tilled);
            mesher->voxelEdited(hit.block);
            sounds.blockEvent(SoundKind::BlockHit, hit.block, tilled, localOf(p)); // a hoe stroke
            swings.start(p.id, true);
            return;
        }
        // Bone meal (tag "fertilizer"): the server grows the target (or sprouts
        // grass) and sends the result; the prediction keeps the block as it is
        // so edits and predictions stay paired.
        if (deps.content && !stack.empty() && deps.content->items.valid(stack.item) &&
            deps.content->items.info(stack.item).hasTag("fertilizer")) {
            p.edits.push_back({net::EditKind::Place, hit.block, hit.normal, world::kAir});
            predicted.push_back({p.id, hit.block, hit.id, hit.id, 0, 0});
            swings.start(p.id, true);
            return;
        }
        const world::BlockId held = heldBlock(p);
        if (held == world::kInvalidBlock)
            return;
        p.placeHeld = true;
        placeBlockAt(p, held, hit);
    } else if (placeRepeats(p)) {
        if (const world::BlockId held = heldBlock(p); held != world::kInvalidBlock)
            placeBlockAt(p, held, hit);
    }
}

void Client::Impl::tick() {
    DC_PROFILE_ZONE();
    ++sequence;
    const world::CollisionQuery solidFn = [this](ivec3 v) { return collision(v); };
    const world::FluidQuery fluidFn = [this](ivec3 v) { return fluid(v); };
    net::ClientCommands packet;
    for (LocalPlayer& p : players) {
        const platform::InputSnapshot& in = p.input;
        net::PlayerCommand c;
        c.player = p.id;
        c.sequence = sequence;
        c.move.yaw = p.camera.yaw;
        c.pitch = p.camera.pitch;
        c.move.pitch = c.pitch; // the server does the same with PlayerCommand::pitch
        c.selectedSlot = static_cast<u8>(std::min<u32>(p.slot, 255));
        if (in.connected) {
            c.move.move = in.move;
            c.move.jump = in.isDown(platform::Action::Jump);
            c.move.crouch = in.isDown(platform::Action::Crouch);
            c.move.sprint = in.isDown(platform::Action::Sprint);
            // Too hungry to sprint: predict what the server does.
            if (deps.content && !items::canSprint(combat.food(static_cast<u32>(&p - players.data()))))
                c.move.sprint = false;
            c.attack = in.isDown(platform::Action::Break);
            // Right click on an animal: feed, shear, milk, dye or sit a pet (the server decides).
            c.use = (p.drawing && !p.loosed) || p.eating || (p.aimsAtCreature && in.isDown(platform::Action::Place));
            p.loosed = false;
            // Creative: double-tap jump to fly or land. Spectators always fly,
            // through everything (the server sets the same from the mode).
            if (in.wasPressed(platform::Action::Jump) && p.mode == world::GameMode::Creative) {
                if (p.sinceJump < 0.3f) {
                    p.flying = !p.flying;
                    p.sinceJump = 10.0f;
                } else {
                    p.sinceJump = 0.0f;
                }
            }
            if (p.flying && p.state.onGround && !c.move.jump)
                p.flying = false; // landing ends creative flight
            c.move.fly = p.flying;
        }
        p.sinceJump += tickSeconds;
        if (p.mode == world::GameMode::Spectator) {
            c.move.noclip = true;
            c.move.fly = true;
            c.attack = c.use = false;
        }
        if (p.wantStats && sequence - p.statsAskedAt >= 15) {
            c.wantStats = true;
            p.wantStats = false;
            p.statsAskedAt = sequence;
        }
        if (!p.inventoryOps.empty()) {
            c.inventory = p.inventoryOps.front();
            p.inventoryOps.pop_front();
        }
        if (!p.signOps.empty()) {
            c.sign = p.signOps.front();
            p.signOps.pop_front();
        }
        if (!p.chatOut.empty()) {
            c.chat = std::move(p.chatOut.front());
            p.chatOut.pop_front();
        }
        if (!p.edits.empty()) {
            c.edit = p.edits.front();
            p.edits.pop_front();
            // The prediction made at click time now knows its command.
            for (PredictedEdit& e : predicted)
                if (e.player == p.id && e.sequence == 0) {
                    e.sequence = sequence;
                    break;
                }
        }
        if (p.hasState) {
            p.previous = p.state;
            p.state = world::stepMovement(p.state, c.move, solidFn, fluidFn, tickSeconds);
        }
        p.unacked.push_back(c);
        while (p.unacked.size() > 64) // the server keeps at most 64 queued; older ones are lost anyway
            p.unacked.pop_front();
        const usize from = p.unacked.size() > kMaxResend ? p.unacked.size() - kMaxResend : 0;
        packet.commands.insert(packet.commands.end(), p.unacked.begin() + static_cast<std::ptrdiff_t>(from),
                               p.unacked.end());
    }
    send(net::Channel::Unreliable, packet);
}

Client::Client(ClientDeps deps, const ClientConfig& config)
    : m_impl(std::make_unique<Impl>(std::move(deps), config)) {
    Impl& s = *m_impl;
    DC_ASSERT(s.deps.registry && s.deps.renderer);
    s.mesher = std::make_unique<MeshScheduler>(s.world.world(), *s.deps.renderer, s.deps.jobs);

    const usize n = std::clamp<usize>(config.localPlayerNames.size(), 1, platform::kMaxLocalPlayers);
    s.players.resize(n);
    for (usize i = 0; i < n; ++i) {
        s.players[i].name = i < config.localPlayerNames.size() ? config.localPlayerNames[i]
                                                              : std::format("Player {}", i + 1);
        s.players[i].camera.position = vec3(0.5f, 64.0f, 0.5f);
        s.players[i].thirdPerson = config.startInThirdPerson;
    }
    s.waterSource = world::findFluidBlocks(*s.deps.registry).water.source;
    s.doors = world::DoorTable(*s.deps.registry);
    s.circuits = world::CircuitTable(*s.deps.registry);
    s.effects.setBreakListener([&s](const BreakEvent& e) {
        s.sounds.blockEvent(SoundKind::BlockBreak, e.voxel, e.block, e.local ? s.breakLocal : kNoLocalPlayer);
    });
    s.ears.reserve(n);
    if (!config.avatarModel.empty())
        s.avatar.load(*s.deps.renderer, config.avatarModel, config.avatarHeight, config.avatarYawDegrees);
    s.entityView.setPlayerBoxes(!s.avatar.loaded());
    s.entityView.setItemBoxes(s.deps.content == nullptr); // survival: textured pickups (item_quads)
    if (!config.figureModels.empty() && s.figures.load(*s.deps.renderer, config.figureModels) > 0)
        s.entityView.setFigures(&s.figures);
    for (world::BlockId id = 1; id < s.deps.registry->size(); ++id) {
        const world::BlockInfo& info = s.deps.registry->info(id);
        // One slot per family: orientation variants are picked when placing.
        if ((info.solid || world::isSign(info)) && info.hardness >= 0.0f && info.family == id)
            s.hotbar.push_back(id);
    }
    if (!s.deps.transport) {
        DC_LOG_ERROR("client: no transport");
        s.state = ClientState::Disconnected;
    }
}

Client::~Client() {
    if (m_impl->deps.transport && m_impl->state == ClientState::Connected) {
        m_impl->send(net::Channel::Reliable, net::Disconnect{"client closed"});
        m_impl->deps.transport->flush();
    }
}

std::span<const render::View> Client::frame(f32 dt, std::span<const platform::InputSnapshot> inputs, f32 aspect) {
    DC_PROFILE_ZONE();
    Impl& s = *m_impl;

    s.sounds.beginFrame();
    s.receive();
    s.reconcile();
    s.rollBackUnconfirmedEdits();
    s.frameDt = std::clamp(dt, 0.0f, 0.25f);
    s.time += static_cast<f64>(s.frameDt);

    // Look, targets and clicks every frame, so aiming and editing never wait for a tick.
    const world::World& w = s.world.world();
    const f32 alpha = static_cast<f32>(std::clamp(s.tickAccum / s.tickSeconds, 0.0, 1.0));
    for (usize i = 0; i < s.players.size(); ++i) {
        LocalPlayer& p = s.players[i];
        p.input = i < inputs.size() ? inputs[i] : platform::InputSnapshot{};
        if (p.input.connected)
            p.camera.addLook(p.input.look);
        if (p.input.wasPressed(platform::Action::ToggleCamera))
            p.thirdPerson = !p.thirdPerson;
        p.correction *= std::exp(-kSmoothRate * std::max(dt, 0.0f));
        if (p.hasState) {
            const vec3 feet = glm::mix(p.previous.position, p.state.position, alpha) + p.correction;
            p.camera.position = feet + vec3(0.0f, eyeHeight(p.state), 0.0f);
            p.feet = feet;
            if (p.hasLastFeet) {
                const vec3 d = feet - p.lastFeet;
                const f32 dist = std::sqrt(d.x * d.x + d.z * d.z);
                if (dist < kSnapDistance) // teleports and respawns don't spin the feet
                    p.walkPhase = std::fmod(p.walkPhase + dist * kWalkPhasePerMetre, 2.0f * std::numbers::pi_v<f32> * 64.0f);
            }
            p.lastFeet = feet;
            p.hasLastFeet = true;
        }
        p.target = p.hasState ? w.raycast(p.camera.crosshairRay(), kReach) : std::nullopt;
        // A creature in front of the block under the crosshair: left click
        // attacks it instead of mining (and the HUD names it).
        std::optional<EntityPick> foe;
        if (p.hasState) {
            const world::Ray ray = p.camera.crosshairRay();
            foe = pickEntity(s.entityView.smoothed(), ray.origin, glm::normalize(ray.direction), kTargetDistance);
            if (foe && p.target && p.target->distance < foe->distance)
                foe.reset(); // behind a wall
            if (foe && foe->distance <= kReach && p.target)
                p.target.reset();
        }
        p.aimsAtCreature = foe && foe->distance <= kReach;
        // Using a villager opens its trade screen (the server checks reach and that it is awake).
        if (foe && foe->distance <= kReach && s.survival && p.input.connected &&
            p.input.wasPressed(platform::Action::Place) &&
            creatures::defaultCatalog().get(foe->archetype).temperament == creatures::Temperament::Villager) {
            net::InventoryRequest open;
            open.op = net::InventoryOp::OpenTrade;
            open.entity = foe->id;
            p.inventoryOps.push_back(open);
            p.input.down.reset(static_cast<usize>(platform::Action::Place));
            p.input.pressed.reset(static_cast<usize>(platform::Action::Place));
        }
        const items::ItemDesc* held = s.heldItem(p);
        const bool bow = held && held->weapon.type == items::WeaponClass::Bow;
        if (bow) { // right click draws the bow instead of placing; left click still mines
            p.input.down.reset(static_cast<usize>(platform::Action::Place));
            p.input.pressed.reset(static_cast<usize>(platform::Action::Place));
        }
        if (s.state == ClientState::Connected)
            s.handleClicks(p);
        const bool attacking = p.input.connected && p.input.isDown(platform::Action::Break) && !p.target && !bow;
        const bool drawing = p.input.connected && bow && i < inputs.size() && inputs[i].isDown(platform::Action::Place);
        if (p.drawing && !drawing)
            p.loosed = true; // a release shorter than a tick still fires
        p.drawing = drawing;
        p.eating = p.input.connected && s.state == ClientState::Connected && s.wantsToEat(p, held, s.combat.food(static_cast<u32>(i)));
        if (s.combat.updateEating(static_cast<u32>(i), held, p.eating, s.frameDt)) {
            SoundEvent bite;
            bite.kind = held && held->isDrinkable() ? SoundKind::Drink : SoundKind::Eat;
            bite.position = p.camera.position;
            bite.local = static_cast<u32>(i);
            s.sounds.raiseLater(bite);
        }
        const u32 before = s.combat.localSwings(static_cast<u32>(i));
        s.combat.updateLocal(static_cast<u32>(i), held, attacking, drawing, foe, s.frameDt);
        s.combat.setBoss(static_cast<u32>(i), p.hasState ? nearestBoss(s.entityView.smoothed(), p.camera.position, 48.0f)
                                                         : std::nullopt);
        if (s.combat.localSwings(static_cast<u32>(i)) != before)
            s.swings.start(p.id, true);
        s.sounds.localSwings(static_cast<u32>(i), s.combat.localSwings(static_cast<u32>(i)), p.camera.position);
        s.sounds.localBow(static_cast<u32>(i), drawing, p.camera.position);
        if (p.target && w.getBlock(p.target->block) == world::kAir)
            p.target.reset(); // just broken
    }

    // Fixed-rate commands and prediction.
    if (s.state == ClientState::Connected) {
        s.tickAccum += std::max(dt, 0.0f);
        u32 ticks = 0;
        while (s.tickAccum >= s.tickSeconds && ticks < kMaxTicksPerFrame) {
            s.tickAccum -= s.tickSeconds;
            s.tick();
            ++ticks;
        }
        if (ticks == kMaxTicksPerFrame)
            s.tickAccum = std::min<f64>(s.tickAccum, s.tickSeconds);
    }
    if (s.deps.transport)
        s.deps.transport->flush();

    // Footsteps, landings, splashes, containers and worn-out tools of our own players.
    for (usize i = 0; i < s.players.size(); ++i) {
        const LocalPlayer& p = s.players[i];
        const auto local = static_cast<u32>(i);
        if (p.hasState)
            s.sounds.localMove(local, p.feet, p.state.velocity, p.state.onGround, s.frameDt);
        const net::ContainerSnapshot* open = s.survival ? s.world.container(p.id) : nullptr;
        s.sounds.localContainer(local, open);
        s.sounds.localInventory(local, s.survival ? s.world.inventory(p.id) : nullptr, open, s.deps.content,
                                p.camera.position);
    }
    s.sounds.update(s.frameDt);

    // Meshes for whatever changed.
    s.playerVoxels.clear();
    for (const LocalPlayer& p : s.players)
        s.playerVoxels.push_back(world::voxelAt(p.camera.position));
    s.mesher->update(s.playerVoxels, s.config.maxMeshJobsPerFrame, s.config.maxUploadsPerFrame);

    // Creatures and other players, interpolated and posed as boxes.
    const auto n = static_cast<u32>(s.players.size());
    s.localIds.clear();
    s.cameraPositions.clear();
    for (const LocalPlayer& p : s.players) {
        s.localIds.push_back(p.id);
        s.cameraPositions.push_back(p.camera.position);
    }
    const f32 entityDistance = n > 1 ? 96.0f : 128.0f;
    s.deps.renderer->setEntityBoxes(
        s.entityView.build(dt, 1.0f / s.tickSeconds, s.localIds, s.cameraPositions, entityDistance));

    // One view per local player.
    const std::vector<render::Viewport> layout = render::splitScreenLayout(n);
    const f32 dist = n > 1 ? s.config.viewDistanceSplitScreen : s.config.viewDistanceSingle;
    s.views.clear();
    for (u32 i = 0; i < n; ++i) {
        const LocalPlayer& p = s.players[i];
        const render::Viewport& vp = layout[i];
        const f32 vpAspect = aspect * (vp.width / vp.height);
        render::View v = p.thirdPerson ? s.thirdPersonCamera(p).makeView(vp, vpAspect, dist)
                                       : p.camera.makeView(vp, vpAspect, dist);
        applyMediumFog(v, w);
        v.timeOfDay = s.world.dayLength() > 0 ? world::timeOfDayAt(s.world.dayClock(), s.world.dayLength()) : -1.0f;
        if (const net::EffectsSnapshot* fx = s.world.effects(p.id))
            for (const net::EffectInfo& e : fx->effects)
                if (e.type == static_cast<u8>(items::EffectType::NightVision)) // fades over its last ten seconds
                    v.nightVision = std::min(1.0f, static_cast<f32>(e.seconds) / 10.0f);
        if (p.target) {
            v.hasHighlight = true;
            v.highlightVoxel = p.target->block;
        }
        s.views.push_back(v);
    }
    s.ears.clear();
    for (const render::View& v : s.views) {
        const mat4& vm = v.viewMatrix; // world -> view: row 2 is the backward axis
        s.ears.push_back({v.position, glm::normalize(-vec3(vm[0][2], vm[1][2], vm[2][2]))});
    }
    s.buildAvatars(dt, entityDistance); // after the views: hiding uses the real camera positions

    // Item pickups lying in the world, cracks on blocks being mined, break chips and dust.
    s.effects.update(s.frameDt, w);
    s.combat.update(s.frameDt);
    if (s.deps.renderer) {
        s.worldQuads.clear();
        s.appendArmor();
        const f32 t = static_cast<f32>(std::fmod(s.time, 3600.0));
        if (s.deps.content)
            for (const net::EntityState& e : s.entityView.items())
                appendItemPickup(s.worldQuads, *s.deps.content, *s.deps.registry, e.item, e.count, e.position, t);
        for (u32 i = 0; i < n; ++i) {
            const LocalPlayer& p = s.players[i];
            if (!p.mining || !p.target)
                continue;
            const f32 hardness = s.breakSeconds(p, p.target->id);
            if (hardness > 0.0f)
                appendCracks(s.worldQuads, *p.mining, p.miningSeconds / hardness, 1u << i);
        }
        s.effectViews.clear();
        for (u32 i = 0; i < n; ++i)
            s.effectViews.push_back(effectView(s.views[i].viewMatrix, s.views[i].position, 1u << i));
        s.effects.appendQuads(s.worldQuads, s.effectViews);
        s.cameraRights.clear();
        s.cameraEyes.clear();
        for (u32 i = 0; i < n; ++i) {
            const mat4& vm = s.views[i].viewMatrix;
            s.cameraRights.push_back(glm::normalize(vec3(vm[0][0], vm[1][0], vm[2][0])));
            s.cameraEyes.push_back(s.views[i].position);
        }
        s.combat.appendQuads(s.worldQuads, s.cameraRights, s.cameraEyes);
        appendSignTexts(s.worldQuads, w, s.world.signs(), s.cameraEyes);
        s.appendHeldItems();
        s.deps.renderer->setWorldQuads(s.worldQuads);
    }

    tools::FrameStats stats = tools::latestFrameStats();
    const MeshSchedulerStats ms = s.mesher->stats();
    stats.chunksLoaded = static_cast<u32>(w.chunkCount());
    stats.chunksMeshQueued = ms.queued + ms.inFlight;
    if (s.deps.transport) {
        const net::TransportStats ts = s.deps.transport->stats(net::kServerConnection);
        stats.rttMs = ts.rttMs;
        stats.packetLossPercent = ts.lossPercent;
    }
    tools::publishFrameStats(stats);
    return s.views;
}

ClientState Client::state() const { return m_impl->state; }

const net::InventorySnapshot* Client::inventory(u32 local) const {
    const Impl& s = *m_impl;
    if (local >= s.players.size() || !s.survival)
        return nullptr;
    return s.world.inventory(s.players[local].id);
}

u32 Client::selectedSlot(u32 local) const {
    return local < m_impl->players.size() ? m_impl->players[local].slot : 0;
}

void Client::requestCraft(u32 local, items::RecipeId recipe, u8 times) {
    if (local < m_impl->players.size())
        m_impl->players[local].inventoryOps.push_back({net::InventoryOp::Craft, recipe, times, 0, 0});
}

void Client::requestDrop(u32 local, u8 slot, u8 count) {
    if (local >= m_impl->players.size())
        return;
    m_impl->players[local].inventoryOps.push_back({net::InventoryOp::Drop, 0, count, slot, 0});
    SoundEvent e;
    e.kind = SoundKind::ItemDrop;
    e.position = m_impl->players[local].camera.position;
    e.local = local;
    m_impl->sounds.raiseLater(e);
}

bool Client::stationNear(u32 local, world::BlockId station, f32 reach) const {
    const Impl& s = *m_impl;
    if (local >= s.players.size() || station == world::kInvalidBlock || !s.players[local].hasState)
        return false;
    const world::MoveState& m = s.players[local].state;
    const vec3 eye = m.position + vec3(0.0f, eyeHeight(m), 0.0f);
    const world::World& w = s.world.world();
    const ivec3 lo = world::voxelAt(eye - vec3(reach)), hi = world::voxelAt(eye + vec3(reach));
    for (i32 y = lo.y; y <= hi.y; ++y)
        for (i32 z = lo.z; z <= hi.z; ++z)
            for (i32 x = lo.x; x <= hi.x; ++x) {
                const ivec3 v(x, y, z);
                if (!w.hasChunk(world::chunkOf(v)))
                    continue;
                const world::BlockId b = w.getBlock(v);
                if ((s.deps.content ? s.deps.content->familyOf(b) : b) != station)
                    continue;
                const vec3 closest = glm::clamp(eye, vec3(v), vec3(v) + vec3(1.0f));
                if (glm::distance(eye, closest) <= reach)
                    return true;
            }
    return false;
}

void Client::requestMoveSlot(u32 local, u8 from, u8 to, u8 count) {
    if (local >= m_impl->players.size())
        return;
    if (count == 0)
        m_impl->players[local].inventoryOps.push_back({net::InventoryOp::MoveSlot, 0, 1, from, to});
    else
        m_impl->players[local].inventoryOps.push_back({net::InventoryOp::MoveCount, 0, count, from, to});
}
const net::ContainerSnapshot* Client::container(u32 local) const {
    const Impl& s = *m_impl;
    if (local >= s.players.size() || !s.survival)
        return nullptr;
    return s.world.container(s.players[local].id);
}

void Client::requestOpenContainer(u32 local, ivec3 voxel) {
    if (local >= m_impl->players.size())
        return;
    net::InventoryRequest open;
    open.op = net::InventoryOp::OpenContainer;
    open.container = voxel;
    m_impl->players[local].inventoryOps.push_back(open);
}

void Client::requestEnchant(u32 local, u8 offer) {
    if (local >= m_impl->players.size())
        return;
    net::InventoryRequest r;
    r.op = net::InventoryOp::Enchant;
    r.to = offer;
    m_impl->players[local].inventoryOps.push_back(r);
}

void Client::requestCloseContainer(u32 local) {
    if (local >= m_impl->players.size())
        return;
    net::InventoryRequest close;
    close.op = net::InventoryOp::CloseContainer;
    m_impl->players[local].inventoryOps.push_back(close);
}

std::optional<world::BlockId> Client::takeStationUse(u32 local) {
    if (local >= m_impl->players.size())
        return std::nullopt;
    std::optional<world::BlockId> b = m_impl->players[local].stationUse;
    m_impl->players[local].stationUse.reset();
    return b;
}

std::optional<SignEdit> Client::takeSignEdit(u32 local) {
    if (local >= m_impl->players.size())
        return std::nullopt;
    std::optional<SignEdit> e = std::move(m_impl->players[local].signEdit);
    m_impl->players[local].signEdit.reset();
    return e;
}

void Client::requestSignText(u32 local, ivec3 voxel, const world::SignLines& lines) {
    if (local < m_impl->players.size())
        m_impl->players[local].signOps.push_back({true, voxel, world::sanitizeSignLines(lines)});
}

void Client::sendChat(u32 local, std::string text) {
    if (local >= m_impl->players.size())
        return;
    text = net::sanitizeChat(text);
    if (!text.empty())
        m_impl->players[local].chatOut.push_back(std::move(text));
}

std::vector<net::ChatMessage> Client::takeChat(u32 local) {
    if (local >= m_impl->players.size())
        return {};
    return std::exchange(m_impl->players[local].chatIn, {});
}

std::span<const std::string> Client::advancements(u32 local) const {
    if (local >= m_impl->players.size())
        return {};
    return m_impl->players[local].advancements;
}

std::vector<std::string> Client::takeNewAdvancements(u32 local) {
    if (local >= m_impl->players.size())
        return {};
    return std::exchange(m_impl->players[local].newAdvancements, {});
}

void Client::requestStats(u32 local) {
    if (local < m_impl->players.size())
        m_impl->players[local].wantStats = true;
}

std::span<const net::StatValue> Client::stats(u32 local) const {
    if (local >= m_impl->players.size())
        return {};
    return m_impl->players[local].stats;
}

void Client::requestCreativeTake(u32 local, items::ItemId item, u8 slot, u8 count) {
    if (local >= m_impl->players.size())
        return;
    net::InventoryRequest r;
    r.op = net::InventoryOp::CreativeTake;
    r.item = item;
    r.to = slot;
    r.times = count;
    m_impl->players[local].inventoryOps.push_back(r);
}

PlayerStatus Client::status(u32 local) const {
    PlayerStatus st = m_impl->combat.status(local);
    if (local < m_impl->players.size()) {
        st.mode = m_impl->players[local].mode;
        if (const net::PlayerHome* h = m_impl->world.home(m_impl->players[local].id)) {
            st.hasHome = true;
            st.home = h->position;
            st.homeIsBed = h->bed;
        }
    }
    st.hardcore = m_impl->hardcore;
    return st;
}

const world::MapStore& Client::map() const { return m_impl->world.map(); }

std::span<const SoundEvent> Client::soundEvents() const { return m_impl->sounds.events(); }
std::span<const Client::Ear> Client::ears() const { return m_impl->ears; }

u32 Client::localPlayerCount() const { return static_cast<u32>(m_impl->players.size()); }

} // namespace dc::client

namespace dc::client {

void Client::requestOpenTrade(u32 local, net::EntityId villager) {
    if (local >= m_impl->players.size())
        return;
    net::InventoryRequest open;
    open.op = net::InventoryOp::OpenTrade;
    open.entity = villager;
    m_impl->players[local].inventoryOps.push_back(open);
}

void Client::requestTrade(u32 local, u16 offer, u8 times) {
    if (local >= m_impl->players.size())
        return;
    net::InventoryRequest buy;
    buy.op = net::InventoryOp::Trade;
    buy.recipe = offer;
    buy.times = std::max<u8>(times, 1);
    m_impl->players[local].inventoryOps.push_back(buy);
}

} // namespace dc::client
