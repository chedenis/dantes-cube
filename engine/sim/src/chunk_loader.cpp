// Background chunk loading and generation (see chunk_loader.hpp).

#include "chunk_loader.hpp"

#include <optional>

#include "dc/core/profile.hpp"

namespace dc::sim {
namespace {

class LockedStore final : public world::RegionStore {
public:
    explicit LockedStore(std::unique_ptr<world::RegionStore> inner) : m_inner(std::move(inner)) {}

    std::optional<world::ChunkData> loadChunk(world::ChunkCoord c) override {
        std::lock_guard lock(m_mutex);
        return m_inner->loadChunk(c);
    }
    bool saveChunk(world::ChunkCoord c, const world::ChunkData& data) override {
        std::lock_guard lock(m_mutex);
        return m_inner->saveChunk(c, data);
    }
    std::optional<world::WorldMeta> loadMeta() override {
        std::lock_guard lock(m_mutex);
        return m_inner->loadMeta();
    }
    bool saveMeta(const world::WorldMeta& meta) override {
        std::lock_guard lock(m_mutex);
        return m_inner->saveMeta(meta);
    }
    bool flush() override {
        std::lock_guard lock(m_mutex);
        return m_inner->flush();
    }

private:
    std::mutex m_mutex;
    std::unique_ptr<world::RegionStore> m_inner;
};

} // namespace

std::unique_ptr<world::RegionStore> lockedStore(std::unique_ptr<world::RegionStore> inner) {
    if (!inner)
        return nullptr;
    return std::make_unique<LockedStore>(std::move(inner));
}

ChunkLoader::ChunkLoader(u32 threads, const worldgen::Generator& generator, world::RegionStore* store)
    : m_generator(generator), m_store(store) {
    m_threads.reserve(threads);
    for (u32 i = 0; i < threads; ++i)
        m_threads.emplace_back([this] { run(); });
}

ChunkLoader::~ChunkLoader() {
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
        m_queue.clear();
    }
    m_wake.notify_all();
    for (std::thread& t : m_threads)
        t.join();
}

bool ChunkLoader::request(world::ChunkCoord c) {
    {
        std::lock_guard lock(m_mutex);
        if (!m_pending.insert(c).second)
            return false;
        m_queue.push_back(c);
    }
    m_wake.notify_one();
    return true;
}

bool ChunkLoader::isPending(world::ChunkCoord c) const {
    std::lock_guard lock(m_mutex);
    return m_pending.contains(c);
}

usize ChunkLoader::pendingCount() const {
    std::lock_guard lock(m_mutex);
    return m_pending.size();
}

void ChunkLoader::collect(std::vector<Loaded>& out) {
    std::lock_guard lock(m_mutex);
    for (Loaded& l : m_done) {
        m_pending.erase(l.coord);
        out.push_back(std::move(l));
    }
    m_done.clear();
}

void ChunkLoader::run() {
    for (;;) {
        world::ChunkCoord c;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [&] { return m_stop || !m_queue.empty(); });
            if (m_stop)
                return;
            c = m_queue.front();
            m_queue.pop_front();
        }
        DC_PROFILE_ZONE();
        Loaded l{c, {}, false};
        std::optional<world::ChunkData> saved = m_store ? m_store->loadChunk(c) : std::nullopt;
        if (saved) {
            l.data = std::move(*saved);
            l.fromSave = true;
        } else {
            l.data = m_generator.generate(c);
        }
        std::lock_guard lock(m_mutex);
        m_done.push_back(std::move(l));
    }
}

} // namespace dc::sim
