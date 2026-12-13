// WS0 reference implementation: dense storage. WS2 owns this file and moves it
// to palette compression; the public API in chunk.hpp stays the same.

#include "dc/world/chunk.hpp"

#include <algorithm>
#include <cstring>

#include "dc/core/assert.hpp"

namespace dc::world {

ChunkData::ChunkData() : ChunkData(kAir) {}
ChunkData::ChunkData(BlockId fill) : m_blocks(kChunkVolume, fill) {}

BlockId ChunkData::get(ivec3 l) const {
    DC_ASSERT(isLocalInBounds(l));
    return m_blocks[localIndex(l)];
}
BlockId ChunkData::get(u32 i) const {
    DC_ASSERT(i < kChunkVolume);
    return m_blocks[i];
}
void ChunkData::set(ivec3 l, BlockId id) {
    DC_ASSERT(isLocalInBounds(l));
    set(localIndex(l), id);
}
void ChunkData::set(u32 i, BlockId id) {
    DC_ASSERT(i < kChunkVolume);
    if (m_blocks[i] != id) {
        m_blocks[i] = id;
        ++m_revision;
    }
}
void ChunkData::fill(BlockId id) {
    std::fill(m_blocks.begin(), m_blocks.end(), id);
    ++m_revision;
}
bool ChunkData::isUniform() const {
    return std::all_of(m_blocks.begin(), m_blocks.end(), [&](BlockId b) { return b == m_blocks[0]; });
}
void ChunkData::copyTo(std::span<BlockId> dst) const {
    DC_VERIFY(dst.size() == kChunkVolume);
    std::copy(m_blocks.begin(), m_blocks.end(), dst.begin());
}
void ChunkData::copyFrom(std::span<const BlockId> src) {
    DC_VERIFY(src.size() == kChunkVolume);
    std::copy(src.begin(), src.end(), m_blocks.begin());
    ++m_revision;
}
usize ChunkData::memoryBytes() const { return m_blocks.capacity() * sizeof(BlockId); }

// Format v1 (WS0): [u8 version=1][u8 kind] kind 0 = uniform: [u16 id]; kind 1 = raw: 32768 x u16 little-endian.
namespace {
constexpr u8 kChunkFormatVersion = 1;
void putU16(std::vector<std::byte>& out, u16 v) {
    out.push_back(static_cast<std::byte>(v & 0xFF));
    out.push_back(static_cast<std::byte>(v >> 8));
}
u16 getU16(std::span<const std::byte> in, usize at) {
    return static_cast<u16>(static_cast<u16>(in[at]) | (static_cast<u16>(in[at + 1]) << 8));
}
} // namespace

std::vector<std::byte> encodeChunk(const ChunkData& chunk) {
    std::vector<std::byte> out;
    out.push_back(static_cast<std::byte>(kChunkFormatVersion));
    if (chunk.isUniform()) {
        out.push_back(std::byte{0});
        putU16(out, chunk.get(0u));
        return out;
    }
    out.push_back(std::byte{1});
    out.reserve(2 + kChunkVolume * 2);
    for (u32 i = 0; i < kChunkVolume; ++i)
        putU16(out, chunk.get(i));
    return out;
}

std::optional<ChunkData> decodeChunk(std::span<const std::byte> in) {
    if (in.size() < 2 || static_cast<u8>(in[0]) != kChunkFormatVersion)
        return std::nullopt;
    const auto kind = static_cast<u8>(in[1]);
    if (kind == 0 && in.size() == 4)
        return ChunkData(getU16(in, 2));
    if (kind == 1 && in.size() == 2 + kChunkVolume * 2) {
        ChunkData c;
        std::vector<BlockId> dense(kChunkVolume);
        for (u32 i = 0; i < kChunkVolume; ++i)
            dense[i] = getU16(in, 2 + i * 2);
        c.copyFrom(dense);
        return c;
    }
    return std::nullopt;
}

} // namespace dc::world
