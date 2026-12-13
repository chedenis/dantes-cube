// WS2: palette-compressed chunk storage behind the frozen chunk.hpp API.
//
// The frozen header gives ChunkData one private member, a std::vector<u16>
// (m_blocks). We keep using it, but as a flat word buffer instead of a dense
// array, so the header does not change and the chunk stays one contiguous
// block of plain data (cheap to copy to jobs, the network and disk):
//
//   word 0              bits per voxel index: 0, 1, 2, 4, 8 or 16
//   word 1              palette entries in use (n)
//   words 2 .. 2+cap    palette (cap = 1 << bits for bits <= 8, 0 for 16)
//   words 2+cap ..      packed indices, 16/bits per word, voxel i in word i/(16/bits)
//
//   bits 0   uniform chunk: one palette entry, no index words (3 words total)
//   bits 16  direct mode: no palette, every word is a BlockId
//
// Index widths are powers of two so an index never straddles a word. A typical
// terrain chunk (2..16 block types) costs 2..8 KiB instead of 64 KiB.

#include "dc/world/chunk.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#include "dc/core/assert.hpp"

namespace dc::world {
namespace {

constexpr usize kHeaderWords = 2;
constexpr u16 kNoSlot = 0xFFFF;

constexpr u32 log2Bits(u32 bits) { return bits == 1 ? 0 : bits == 2 ? 1 : bits == 4 ? 2 : bits == 8 ? 3 : 4; }
constexpr u32 paletteCap(u32 bits) { return bits >= 16 ? 0u : 1u << bits; }
constexpr u32 dataWords(u32 bits) { return kChunkVolume * bits / 16; }
constexpr usize totalWords(u32 bits) { return kHeaderWords + paletteCap(bits) + dataWords(bits); }

// Smallest supported index width that can address `n` palette entries.
constexpr u32 bitsFor(u32 n) {
    if (n <= 1)
        return 0;
    if (n <= 2)
        return 1;
    if (n <= 4)
        return 2;
    if (n <= 16)
        return 4;
    if (n <= 256)
        return 8;
    return 16;
}

// Reads index `i` from a packed layout (bits in 1..16).
inline u32 readIndex(const u16* data, u32 bits, u32 i) {
    const u32 lb = log2Bits(bits);
    const u32 perWordShift = 4 - lb; // log2(16 / bits)
    const u32 word = data[i >> perWordShift];
    const u32 shift = (i & ((1u << perWordShift) - 1)) << lb;
    const u32 mask = bits == 16 ? 0xFFFFu : (1u << bits) - 1;
    return (word >> shift) & mask;
}

inline void writeIndex(u16* data, u32 bits, u32 i, u32 value) {
    const u32 lb = log2Bits(bits);
    const u32 perWordShift = 4 - lb;
    u16& word = data[i >> perWordShift];
    const u32 shift = (i & ((1u << perWordShift) - 1)) << lb;
    const u32 mask = (bits == 16 ? 0xFFFFu : (1u << bits) - 1) << shift;
    word = static_cast<u16>((word & ~mask) | ((value << shift) & mask));
}

// Per-thread scratch: id -> palette slot (all kNoSlot between uses) and a dense chunk.
struct Scratch {
    std::array<u16, 65536> slotOf;
    std::array<BlockId, kChunkVolume> dense;
    Scratch() { slotOf.fill(kNoSlot); }
};
Scratch& scratch() {
    thread_local Scratch s; // ~192 KiB once per thread, never per call
    return s;
}

// Builds the tightest layout for a dense array into `out` (palette in first-seen order,
// so the result is deterministic for equal inputs).
void packDense(std::span<const BlockId> dense, std::vector<u16>& out) {
    Scratch& s = scratch();
    std::array<u16, 257> palette{};
    u32 n = 0;
    for (BlockId id : dense) {
        if (s.slotOf[id] != kNoSlot)
            continue;
        if (n < 257)
            palette[n] = id;
        s.slotOf[id] = static_cast<u16>(n++);
        if (n > 256)
            break; // direct mode; exact count no longer matters
    }
    const u32 bits = bitsFor(n);
    out.assign(totalWords(bits), 0);
    out[0] = static_cast<u16>(bits);
    if (bits == 16) {
        out[1] = 0;
        std::memcpy(out.data() + kHeaderWords, dense.data(), kChunkVolume * sizeof(BlockId));
    } else {
        out[1] = static_cast<u16>(n);
        for (u32 p = 0; p < n; ++p)
            out[kHeaderWords + p] = palette[p];
        if (bits > 0) {
            u16* data = out.data() + kHeaderWords + paletteCap(bits);
            const u32 perWord = 16 / bits;
            const BlockId* src = dense.data();
            for (u32 wi = 0; wi < dataWords(bits); ++wi) {
                u32 word = 0;
                for (u32 k = 0; k < perWord; ++k)
                    word |= static_cast<u32>(s.slotOf[*src++]) << (k * bits);
                data[wi] = static_cast<u16>(word);
            }
        }
    }
    // Reset only the slots we touched.
    for (u32 p = 0; p < std::min(n, 257u); ++p)
        s.slotOf[palette[p]] = kNoSlot;
    if (n > 256)
        for (BlockId id : dense)
            s.slotOf[id] = kNoSlot;
}

void unpackTo(const std::vector<u16>& w, std::span<BlockId> dst) {
    const u32 bits = w[0];
    if (bits == 0) {
        std::fill(dst.begin(), dst.end(), w[kHeaderWords]);
        return;
    }
    if (bits == 16) {
        std::memcpy(dst.data(), w.data() + kHeaderWords, kChunkVolume * sizeof(BlockId));
        return;
    }
    const u16* palette = w.data() + kHeaderWords;
    const u16* data = palette + paletteCap(bits);
    const u32 perWord = 16 / bits;
    const u32 mask = (1u << bits) - 1;
    u32 i = 0;
    for (u32 wi = 0; wi < dataWords(bits); ++wi) {
        u32 word = data[wi];
        for (u32 k = 0; k < perWord; ++k, word >>= bits)
            dst[i++] = palette[word & mask];
    }
}

} // namespace

ChunkData::ChunkData() : ChunkData(kAir) {}
ChunkData::ChunkData(BlockId fillId) : m_blocks{0, 1, fillId} {}

BlockId ChunkData::get(ivec3 l) const {
    DC_ASSERT(isLocalInBounds(l));
    return get(localIndex(l));
}

BlockId ChunkData::get(u32 i) const {
    DC_ASSERT(i < kChunkVolume);
    const u16* w = m_blocks.data();
    const u32 bits = w[0];
    if (bits == 0)
        return w[kHeaderWords];
    if (bits == 16)
        return w[kHeaderWords + i];
    const u16* palette = w + kHeaderWords;
    return palette[readIndex(palette + paletteCap(bits), bits, i)];
}

void ChunkData::set(ivec3 l, BlockId id) {
    DC_ASSERT(isLocalInBounds(l));
    set(localIndex(l), id);
}

void ChunkData::set(u32 i, BlockId id) {
    DC_ASSERT(i < kChunkVolume);
    if (get(i) == id)
        return;
    ++m_revision;

    u32 bits = m_blocks[0];
    if (bits == 16) {
        m_blocks[kHeaderWords + i] = id;
        return;
    }

    // Find or add the palette slot.
    u32 n = m_blocks[1];
    u32 slot = n;
    for (u32 p = 0; p < n; ++p)
        if (m_blocks[kHeaderWords + p] == id) {
            slot = p;
            break;
        }
    if (slot == n && n == paletteCap(bits)) {
        // Palette full. Drop unused entries first; widen if that frees too little,
        // so a full-but-busy palette never repacks on every new id.
        Scratch& s = scratch();
        unpackTo(m_blocks, s.dense);
        s.dense[i] = id;
        packDense(s.dense, m_blocks);
        const u32 newBits = m_blocks[0];
        const u32 used = m_blocks[1];
        const u32 cap = paletteCap(newBits);
        if (newBits != 16 && newBits != 0 && cap - used < std::max(1u, cap / 8)) {
            // Re-lay out at the next width with the same palette.
            const u32 wider = newBits == 4 ? 8 : newBits == 8 ? 16 : newBits * 2;
            if (wider == 16) {
                m_blocks.assign(totalWords(16), 0);
                m_blocks[0] = 16;
                std::memcpy(m_blocks.data() + kHeaderWords, s.dense.data(), kChunkVolume * sizeof(BlockId));
            } else {
                std::vector<u16> grown(totalWords(wider), 0);
                grown[0] = static_cast<u16>(wider);
                grown[1] = static_cast<u16>(used);
                std::copy_n(m_blocks.data() + kHeaderWords, used, grown.data() + kHeaderWords);
                const u16* oldData = m_blocks.data() + kHeaderWords + cap;
                u16* newData = grown.data() + kHeaderWords + paletteCap(wider);
                for (u32 v = 0; v < kChunkVolume; ++v)
                    writeIndex(newData, wider, v, readIndex(oldData, newBits, v));
                m_blocks.swap(grown);
            }
        }
        return; // voxel i already written by the repack
    }
    if (slot == n) {
        m_blocks[kHeaderWords + n] = id;
        m_blocks[1] = static_cast<u16>(n + 1);
    }
    if (bits == 0) {
        // Uniform with a free palette slot can't happen (cap 1); handled above.
        DC_UNREACHABLE();
    }
    writeIndex(m_blocks.data() + kHeaderWords + paletteCap(bits), bits, i, slot);
}

void ChunkData::fill(BlockId id) {
    m_blocks.assign({0, 1, id});
    m_blocks.shrink_to_fit();
    ++m_revision;
}

bool ChunkData::isUniform() const {
    const u32 bits = m_blocks[0];
    if (bits == 0)
        return true;
    const u16* data = m_blocks.data() + kHeaderWords + paletteCap(bits);
    // Uniform iff every word equals the first index replicated across the word.
    const u32 first = readIndex(data, bits, 0);
    u32 rep = 0;
    for (u32 k = 0; k < 16; k += bits)
        rep |= first << k;
    const u16 repWord = static_cast<u16>(rep);
    const u32 words = dataWords(bits);
    for (u32 wi = 0; wi < words; ++wi)
        if (data[wi] != repWord)
            return false;
    return true;
}

void ChunkData::copyTo(std::span<BlockId> dst) const {
    DC_VERIFY(dst.size() == kChunkVolume);
    unpackTo(m_blocks, dst);
}

void ChunkData::copyFrom(std::span<const BlockId> src) {
    DC_VERIFY(src.size() == kChunkVolume);
    packDense(src, m_blocks);
    m_blocks.shrink_to_fit();
    ++m_revision;
}

usize ChunkData::memoryBytes() const { return m_blocks.capacity() * sizeof(u16); }

// ---- Serialization ----------------------------------------------------------
//
// v1 (WS0, decode only): [u8 1][u8 kind] kind 0: [u16 id]; kind 1: 32768 x u16.
// v2: [u8 2][u8 bits][u16 n][n x u16 palette][packed index words], little-endian.
//     bits 0: n = 1, no index words. bits 16: n = 0, 32768 ids.
//     Always written in the tightest layout, palette in first-seen order.
namespace {
constexpr u8 kChunkFormatVersion = 2;

void putU16(std::byte*& p, u16 v) {
    *p++ = static_cast<std::byte>(v & 0xFF);
    *p++ = static_cast<std::byte>(v >> 8);
}
u16 getU16(std::span<const std::byte> in, usize at) {
    return static_cast<u16>(static_cast<u16>(in[at]) | (static_cast<u16>(in[at + 1]) << 8));
}
} // namespace

std::vector<std::byte> encodeChunk(const ChunkData& chunk) {
    Scratch& s = scratch();
    chunk.copyTo(s.dense);
    thread_local std::vector<u16> packed;
    packDense(s.dense, packed);
    const u32 bits = packed[0];
    const u32 n = packed[1];
    const u32 words = dataWords(bits);

    std::vector<std::byte> out(4 + (n + words) * 2);
    std::byte* p = out.data();
    *p++ = static_cast<std::byte>(kChunkFormatVersion);
    *p++ = static_cast<std::byte>(bits);
    putU16(p, static_cast<u16>(n));
    for (u32 k = 0; k < n; ++k)
        putU16(p, packed[kHeaderWords + k]);
    const u16* data = packed.data() + kHeaderWords + paletteCap(bits);
    for (u32 k = 0; k < words; ++k)
        putU16(p, data[k]);
    return out;
}

std::optional<ChunkData> decodeChunk(std::span<const std::byte> in) {
    if (in.size() < 2)
        return std::nullopt;
    const auto version = static_cast<u8>(in[0]);
    Scratch& s = scratch();

    if (version == 1) {
        const auto kind = static_cast<u8>(in[1]);
        if (kind == 0 && in.size() == 4)
            return ChunkData(getU16(in, 2));
        if (kind == 1 && in.size() == 2 + kChunkVolume * 2) {
            for (u32 i = 0; i < kChunkVolume; ++i)
                s.dense[i] = getU16(in, 2 + i * 2);
            ChunkData c;
            c.copyFrom(s.dense);
            return c;
        }
        return std::nullopt;
    }
    if (version != kChunkFormatVersion || in.size() < 4)
        return std::nullopt;

    const u32 bits = static_cast<u8>(in[1]);
    const u32 n = getU16(in, 2);
    if (bits != 0 && bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16)
        return std::nullopt;
    if (bits == 16 ? n != 0 : (n == 0 || n > paletteCap(bits)))
        return std::nullopt;
    const u32 words = dataWords(bits);
    if (in.size() != 4 + (static_cast<usize>(n) + words) * 2)
        return std::nullopt;

    if (bits == 0)
        return ChunkData(getU16(in, 4));

    const usize dataAt = 4 + static_cast<usize>(n) * 2;
    if (bits == 16) {
        for (u32 i = 0; i < kChunkVolume; ++i)
            s.dense[i] = getU16(in, dataAt + i * 2);
    } else {
        std::array<u16, 256> palette{};
        for (u32 k = 0; k < n; ++k)
            palette[k] = getU16(in, 4 + k * 2);
        const u32 perWord = 16 / bits;
        const u32 mask = (1u << bits) - 1;
        u32 i = 0;
        for (u32 wi = 0; wi < words; ++wi) {
            u32 word = getU16(in, dataAt + wi * 2);
            for (u32 k = 0; k < perWord; ++k, word >>= bits) {
                const u32 idx = word & mask;
                if (idx >= n)
                    return std::nullopt; // corrupt: index past the palette
                s.dense[i++] = palette[idx];
            }
        }
    }
    ChunkData c;
    c.copyFrom(s.dense);
    return c;
}

} // namespace dc::world
