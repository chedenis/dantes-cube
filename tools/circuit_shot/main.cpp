// dc_circuit_shot: builds small circuit scenes on a grass stage, runs the
// server's CircuitSim and renders offscreen frames, to look at the circuit
// blocks and what they do. Developer tool; uses renderer and sim internals.
//
//   dc_circuit_shot [--out DIR] [--size WxH]
//
// Writes DIR/<scene>_<n>.png for every scene: gallery (every block),
// lamp (lever -> wire -> lamp, wire stepping up a block), logic (AND, OR and
// NOT with their input levers in every combination), clock (a NOT feeding
// itself), piston (push and retract) and sticky (push and pull back).

#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "blocks.hpp"
#include "circuit_sim.hpp"
#include "dc/core/file.hpp"
#include "dc/core/log.hpp"
#include "dc/meshing/mesher.hpp"
#include "dc/world/circuits.hpp"
#include "dc/world/world.hpp"
#include "render_internal.hpp"
#include "test_scene.hpp"

using namespace dc;
using world::BlockId;
using world::CircuitKind;
using world::CircuitPart;
using world::Facing;
using world::LogicOp;

namespace {

struct Args {
    std::filesystem::path out = "circuit_shots";
    u32 width = 960, height = 600;
};

class Stage {
public:
    Stage(render::RendererInternal& r, const world::BlockRegistry& reg, const game::GameBlocks& gb, Args args)
        : m_r(r), m_reg(reg), m_gb(gb), m_args(std::move(args)), m_world(reg), m_sim(reg), m_table(reg) {
        for (i32 cz = -1; cz < 1; ++cz)
            for (i32 cx = -1; cx < 1; ++cx) {
                world::ChunkData ground(gb.core.dirt);
                for (i32 z = 0; z < 32; ++z)
                    for (i32 x = 0; x < 32; ++x)
                        ground.set(ivec3(x, 31, z), gb.core.grass);
                m_world.insertChunk(world::ChunkCoord(cx, -1, cz), std::move(ground));
                m_world.insertChunk(world::ChunkCoord(cx, 0, cz), world::ChunkData(world::kAir));
            }
        m_hooks.immovable = [](ivec3, BlockId) { return false; };
        m_hooks.breakBlock = [this](ivec3 v, BlockId) { m_world.setBlock(v, world::kAir); };
        m_hooks.setDoor = [](ivec3, bool) {};
        m_hooks.pushBodies = [](std::span<const ivec3>, ivec3) {};
    }

    const world::CircuitTable& table() const { return m_table; }

    BlockId find(CircuitPart p) const {
        const BlockId id = m_table.find(p);
        if (id == world::kInvalidBlock)
            DC_LOG_ERROR("no circuit block for kind {}", static_cast<int>(p.kind));
        return id;
    }
    BlockId lever(Facing f, bool on = false) const { return find({CircuitKind::Lever, {}, on, f}); }
    BlockId logic(LogicOp op, Facing f) const { return find({CircuitKind::Logic, {}, false, f, 0, op}); }
    BlockId piston(Facing f, bool sticky) const { return find({CircuitKind::Piston, {}, false, f, 0, {}, sticky}); }

    void put(ivec3 v, BlockId b) {
        m_world.setBlock(v, b);
        m_sim.onBlockChanged(v);
    }
    BlockId at(ivec3 v) const { return m_world.getBlock(v); }
    // Right-click: lever thrown, button pressed, logic mode cycled.
    void use(ivec3 v) {
        const BlockId b = m_sim.used(at(v));
        if (b != world::kInvalidBlock)
            put(v, b);
    }
    void tick(u32 n = 1) {
        for (u32 i = 0; i < n; ++i) {
            std::vector<net::BlockEdit> edits;
            m_sim.step(m_world, ++m_now, {}, m_hooks, edits);
        }
    }
    // Runs until nothing is pending (or `max` ticks).
    void settle(u32 max = 40) {
        for (u32 i = 0; i < max; ++i) {
            tick();
            if (m_sim.pendingLogic() == 0 && i > 4)
                break;
        }
    }

    void shot(const std::string& name, vec3 eye, vec3 look) {
        std::vector<world::ChunkCoord> dirty;
        m_world.drainDirty(dirty);
        m_world.forEachChunk([&](world::ChunkCoord c, const world::ChunkData&) {
            m_r.upload(c, meshing::meshChunk(m_world.gatherNeighborhood(c), m_reg));
        });
        render::View v = render::makeLookAtView(eye, look, render::Viewport{}, {m_args.width, m_args.height}, 96.0f);
        v.drawCrosshair = false;
        for (int i = 0; i < 3; ++i)
            m_r.render(std::span<const render::View>(&v, 1));
        m_r.waitIdle();
        std::vector<u8> pixels;
        uvec2 size;
        const std::filesystem::path p = m_args.out / (name + ".png");
        if (!m_r.readback(pixels, size) || !render::writePng(p.string(), size.x, size.y, pixels))
            DC_LOG_ERROR("could not write {}", p.string());
        else
            DC_LOG_INFO("wrote {}", p.string());
    }

    const game::GameBlocks& gb() const { return m_gb; }

private:
    render::RendererInternal& m_r;
    const world::BlockRegistry& m_reg;
    const game::GameBlocks& m_gb;
    Args m_args;
    world::World m_world;
    sim::CircuitSim m_sim;
    world::CircuitTable m_table;
    sim::CircuitHooks m_hooks;
    net::Tick m_now = 0;
};

using Scene = std::function<void(Stage&)>;

void gallery(Stage& s) {
    const world::CircuitBlocks& c = s.table().blocks();
    // Back row: switches, power and lamps.
    i32 x = -5;
    auto next = [&](i32 z, BlockId b) {
        s.put(ivec3(x, 0, z), b);
        x += 2;
    };
    s.put(ivec3(-7, 0, 0), c.wire); // a short wire with a bend
    s.put(ivec3(-7, 0, 1), c.wire);
    s.put(ivec3(-6, 0, 1), c.wire);
    next(0, s.lever(Facing::East));
    next(0, c.button);
    next(0, c.pressurePlate);
    next(0, c.powerBlock);
    next(0, c.lamp);
    next(0, s.table().withOn(c.lamp, true));
    // Front row: the logic block's three modes, pistons, a hopper over a chest.
    x = -5;
    next(3, s.logic(LogicOp::And, Facing::North));
    next(3, s.logic(LogicOp::Or, Facing::North));
    next(3, s.logic(LogicOp::Not, Facing::North));
    next(3, s.piston(Facing::South, false));
    next(3, s.piston(Facing::South, true));
    s.put(ivec3(x, 0, 3), s.gb().storage.chest);
    s.put(ivec3(x, 1, 3), c.hopper);
    s.shot("gallery", vec3(0.5f, 6.0f, 10.5f), vec3(0.5f, 0.0f, 1.8f));

    // Close-up of the logic block's three modes, seen from above.
    s.shot("gallery_logic", vec3(-2.5f, 3.6f, 6.2f), vec3(-2.5f, 0.2f, 3.4f));
}

// Lever -> wire -> lamp, and a wire climbing a block to a second lamp.
void lamp(Stage& s) {
    const world::CircuitBlocks& c = s.table().blocks();
    s.put(ivec3(-4, 0, 0), s.lever(Facing::East));
    for (i32 x = -3; x <= 1; ++x)
        s.put(ivec3(x, 0, 0), c.wire);
    s.put(ivec3(2, 0, 0), c.lamp);
    // Branch: up a stone block and on to a second lamp.
    s.put(ivec3(-1, 0, 1), c.wire);
    s.put(ivec3(-1, 0, 2), s.gb().core.stone);
    s.put(ivec3(-1, 1, 2), c.wire);
    s.put(ivec3(-1, 0, 3), s.gb().core.stone);
    s.put(ivec3(-1, 1, 3), c.wire);
    s.put(ivec3(-1, 0, 4), s.gb().core.stone);
    s.put(ivec3(-1, 1, 4), c.lamp);
    s.settle();
    const vec3 eye(2.5f, 4.5f, 6.0f), look(-1.0f, 0.3f, 1.5f);
    s.shot("lamp_0", eye, look);
    s.use(ivec3(-4, 0, 0));
    s.settle();
    s.shot("lamp_1", eye, look);
}

// AND, OR and NOT side by side, every lever combination.
void logic(Stage& s) {
    const world::CircuitBlocks& c = s.table().blocks();
    // Each gate faces east: output +X to a wire and lamp, inputs north (left)
    // and south (right) from levers through a wire; NOT reads from the west.
    const i32 xs[3] = {-6, 0, 6};
    const LogicOp ops[3] = {LogicOp::And, LogicOp::Or, LogicOp::Not};
    for (i32 g = 0; g < 3; ++g) {
        const ivec3 o(xs[g], 0, 0);
        s.put(o, s.logic(ops[g], Facing::East));
        s.put(o + ivec3(1, 0, 0), c.wire);
        s.put(o + ivec3(2, 0, 0), c.lamp);
        if (ops[g] == LogicOp::Not) {
            s.put(o + ivec3(-1, 0, 0), c.wire);
            s.put(o + ivec3(-2, 0, 0), s.lever(Facing::South));
        } else {
            s.put(o + ivec3(0, 0, -1), c.wire);
            s.put(o + ivec3(0, 0, -2), s.lever(Facing::East));
            s.put(o + ivec3(0, 0, 1), c.wire);
            s.put(o + ivec3(0, 0, 2), s.lever(Facing::East));
        }
    }
    s.settle();
    const vec3 eye(1.0f, 7.0f, 6.4f), look(1.0f, 0.0f, 0.3f);
    auto leverA = [&](i32 g) { return ivec3(xs[g], 0, -2); };
    auto leverB = [&](i32 g) { return ivec3(xs[g], 0, 2); };
    s.shot("logic_0", eye, look); // all off
    for (i32 g = 0; g < 2; ++g)
        s.use(leverA(g));
    s.use(ivec3(xs[2] - 2, 0, 0));
    s.settle();
    s.shot("logic_1", eye, look); // first input on, NOT input on
    for (i32 g = 0; g < 2; ++g) {
        s.use(leverA(g));
        s.use(leverB(g));
    }
    s.use(ivec3(xs[2] - 2, 0, 0));
    s.settle();
    s.shot("logic_2", eye, look); // second input on, NOT off
    for (i32 g = 0; g < 2; ++g)
        s.use(leverA(g));
    s.settle();
    s.shot("logic_3", eye, look); // both on
}

// A NOT block whose output loops back to its input: it blinks.
void blinkClock(Stage& s) {
    const world::CircuitBlocks& c = s.table().blocks();
    s.put(ivec3(0, 0, 0), s.logic(LogicOp::Not, Facing::East));
    for (const ivec3 v : {ivec3(1, 0, 0), ivec3(1, 0, 1), ivec3(0, 0, 1), ivec3(-1, 0, 1), ivec3(-1, 0, 0)})
        s.put(v, c.wire);
    s.put(ivec3(2, 0, 0), c.lamp);
    const vec3 eye(0.8f, 3.0f, 3.6f), look(0.5f, 0.2f, 0.6f);
    s.tick();
    for (i32 i = 0; i < 8; ++i) {
        s.shot(std::format("clock_{}", i), eye, look);
        s.tick(3);
    }
}

void pistons(Stage& s, bool sticky, const char* name) {
    const world::CircuitBlocks& c = s.table().blocks();
    s.put(ivec3(-3, 0, 0), s.lever(Facing::South));
    s.put(ivec3(-2, 0, 0), c.wire);
    s.put(ivec3(-1, 0, 0), s.piston(Facing::East, sticky));
    s.put(ivec3(0, 0, 0), s.gb().surface.cobblestone);
    s.put(ivec3(1, 0, 0), s.gb().surface.oakPlanks);
    s.put(ivec3(2, 0, 0), s.gb().core.sand);
    s.settle();
    const vec3 eye(0.2f, 3.0f, 4.8f), look(0.0f, 0.4f, 0.3f);
    s.shot(std::format("{}_0", name), eye, look);
    s.use(ivec3(-3, 0, 0));
    s.settle();
    s.shot(std::format("{}_1", name), eye, look);
    s.use(ivec3(-3, 0, 0));
    s.settle();
    s.shot(std::format("{}_2", name), eye, look);
}

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view k = argv[i];
        const std::string_view v = i + 1 < argc ? std::string_view(argv[i + 1]) : "";
        if (k == "--out") {
            a.out = std::string(v);
            ++i;
        } else if (k == "--size") {
            const usize x = v.find('x');
            if (x == std::string_view::npos)
                return false;
            std::from_chars(v.data(), v.data() + x, a.width);
            std::from_chars(v.data() + x + 1, v.data() + v.size(), a.height);
            ++i;
        } else {
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    Args args;
    if (!parse(argc, argv, args)) {
        DC_LOG_ERROR("usage: dc_circuit_shot [--out DIR] [--size WxH]");
        return EXIT_FAILURE;
    }
    std::filesystem::create_directories(args.out);

    render::OffscreenDesc desc;
    desc.width = args.width;
    desc.height = args.height;
    desc.renderer.maxChunks = 256;
    desc.renderer.meshArenaBytes = 32ull << 20;
    auto r = render::createOffscreenRenderer(desc);
    if (!r) {
        DC_LOG_ERROR("no Vulkan 1.3 device (or built without DC_WITH_VULKAN)");
        return EXIT_FAILURE;
    }
    world::BlockRegistry reg;
    const game::GameBlocks gb = game::registerGameBlocks(reg);
    r->loadBlockTextures(reg.textureNames(), fs::executableDir() / "assets" / "textures" / "blocks");

    const std::pair<const char*, Scene> scenes[] = {
        {"gallery", gallery},
        {"lamp", lamp},
        {"logic", logic},
        {"clock", blinkClock},
        {"piston", [](Stage& s) { pistons(s, false, "piston"); }},
        {"sticky", [](Stage& s) { pistons(s, true, "sticky"); }},
    };
    for (const auto& [name, scene] : scenes) {
        Stage stage(*r, reg, gb, args);
        if (!stage.table().valid()) {
            DC_LOG_ERROR("no circuit blocks registered");
            return EXIT_FAILURE;
        }
        DC_LOG_INFO("scene {}", name);
        scene(stage);
    }
    return EXIT_SUCCESS;
}
