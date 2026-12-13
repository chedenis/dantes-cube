// WS0 null renderer: tracks residency for stats and draws nothing.
// WS1 adds the Vulkan backend and makes Renderer::create choose it.

#include <unordered_map>

#include "dc/core/log.hpp"
#include "dc/render/renderer.hpp"

namespace dc::render {
namespace {

class NullRenderer final : public Renderer {
public:
    bool loadBlockTextures(std::span<const std::string>, const std::filesystem::path&) override { return true; }
    void upload(world::ChunkCoord c, const meshing::MeshData& mesh) override {
        if (mesh.empty())
            m_quads.erase(c);
        else
            m_quads[c] = mesh.quadCount();
    }
    void remove(world::ChunkCoord c) override { m_quads.erase(c); }
    void render(std::span<const View>) override {}
    void resize(u32, u32) override {}
    RenderStats stats() const override {
        RenderStats s;
        s.chunksResident = static_cast<u32>(m_quads.size());
        return s;
    }
    bool isNull() const override { return true; }

private:
    std::unordered_map<world::ChunkCoord, u32, world::ChunkCoordHash> m_quads;
};

} // namespace

std::unique_ptr<Renderer> Renderer::create(platform::Window&, const RendererDesc&) {
    DC_LOG_INFO("render: null renderer (build with DC_WITH_VULKAN for the Vulkan backend)");
    return std::make_unique<NullRenderer>();
}

} // namespace dc::render
