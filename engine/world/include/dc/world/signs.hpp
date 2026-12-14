#pragma once
// Sign text (frozen interface). A sign is a block (shape Sign or WallSign,
// see dc/world/shapes.hpp) plus up to kSignLines short lines of text kept
// beside the chunks, keyed by voxel: the server owns the text, saves it next
// to the region files and replicates it with the chunks; clients draw it on
// the board.

#include <array>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/coords.hpp"

namespace dc::world {

inline constexpr u32 kSignLines = 4;
inline constexpr u32 kSignLineChars = 15; // fits the board at the built-in font's size

using SignLines = std::array<std::string, kSignLines>;

struct SignText {
    ivec3 voxel{0};
    SignLines lines; // every line empty = no text (a removal on the wire)
    bool operator==(const SignText&) const = default;
};

bool isSign(const BlockInfo& info); // shape Sign or WallSign
bool signLinesEmpty(const SignLines& lines);
// Keeps printable ASCII (32..126, what the font draws) and cuts each line to
// kSignLineChars. The server applies it to everything players send.
SignLines sanitizeSignLines(const SignLines& lines);

// Where the text goes on a sign block, in voxel-local metres: the centre of
// the writable area just in front of the board, the directions of a line
// (right) and of the lines (up) as seen by a reader, the outward normal, and
// the area's width and height. Zero-size for blocks that are not signs.
struct SignFace {
    vec3 centre{0.0f};
    vec3 right{1.0f, 0.0f, 0.0f};
    vec3 up{0.0f, 1.0f, 0.0f};
    vec3 normal{0.0f, 0.0f, -1.0f};
    vec2 size{0.0f};
};
SignFace signFace(const BlockInfo& info);

// Text of every sign the owner knows about, grouped by chunk so replication
// and chunk unloads are cheap.
class SignStore {
public:
    // Sets the text (sanitized); all-empty lines erase it. True if anything changed.
    bool set(ivec3 voxel, const SignLines& lines);
    bool erase(ivec3 voxel);
    const SignLines* find(ivec3 voxel) const;
    usize size() const { return m_count; }
    void clear();

    // Appends every sign in chunk `c`.
    void collectChunk(ChunkCoord c, std::vector<SignText>& out) const;
    void eraseChunk(ChunkCoord c);
    std::vector<SignText> all() const;
    // Calls fn(const SignText&) for every sign, without allocating (per-frame drawing).
    template <class Fn> void forEach(Fn&& fn) const {
        for (const auto& [chunk, list] : m_byChunk)
            for (const SignText& s : list)
                fn(s);
    }

private:
    std::unordered_map<ChunkCoord, std::vector<SignText>, ChunkCoordHash> m_byChunk;
    usize m_count = 0;
};

// Save-file form ("signs.dcs" in the world folder), versioned.
std::vector<std::byte> encodeSigns(std::span<const SignText> signs);
std::optional<std::vector<SignText>> decodeSigns(std::span<const std::byte> bytes);

} // namespace dc::world
