// Null renderer: tracks residency for stats and draws nothing. Used when the
// build has no Vulkan, the window is headless, or no Vulkan 1.3 device exists.

#include <unordered_map>

#include "render_internal.hpp"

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
    void setEntityBoxes(std::span<const EntityBox> boxes) override { m_boxes = static_cast<u32>(boxes.size()); }
    ModelId addModel(const ModelMesh& mesh) override {
        if (mesh.vertices.empty() || mesh.indices.size() < 3)
            return kNoModel;
        return ++m_models;
    }
    void setModelInstances(std::span<const ModelInstance> instances) override {
        m_instances = static_cast<u32>(instances.size());
    }
    void render(std::span<const View>) override {}
    void resize(u32, u32) override {}
    RenderStats stats() const override {
        RenderStats s;
        s.chunksResident = static_cast<u32>(m_quads.size());
        s.entityBoxes = m_boxes;
        s.modelInstances = m_instances;
        return s;
    }
    void setClimateTint(const ClimateTint&) override {}
    bool isNull() const override { return true; }

private:
    std::unordered_map<world::ChunkCoord, u32, world::ChunkCoordHash> m_quads;
    u32 m_boxes = 0;
    u32 m_models = 0;
    u32 m_instances = 0;
};

} // namespace

std::unique_ptr<Renderer> createNullRenderer() { return std::make_unique<NullRenderer>(); }

} // namespace dc::render
