// Sign text: the store, sanitizing, where the text sits on the board, and the
// save-file encoding.

#include "dc/world/signs.hpp"

#include <algorithm>

namespace dc::world {

bool isSign(const BlockInfo& info) {
    return info.shape == BlockShape::Sign || info.shape == BlockShape::WallSign;
}

bool signLinesEmpty(const SignLines& lines) {
    return std::all_of(lines.begin(), lines.end(), [](const std::string& l) { return l.empty(); });
}

SignLines sanitizeSignLines(const SignLines& lines) {
    SignLines out;
    for (u32 i = 0; i < kSignLines; ++i) {
        for (char c : lines[i]) {
            const auto u = static_cast<u8>(c);
            if (u < 32 || u > 126)
                continue;
            if (out[i].size() >= kSignLineChars)
                break;
            out[i] += c;
        }
        // Trailing spaces draw nothing; dropping them keeps "blank" signs empty.
        while (!out[i].empty() && out[i].back() == ' ')
            out[i].pop_back();
    }
    return out;
}

SignFace signFace(const BlockInfo& info) {
    SignFace f;
    if (!isSign(info))
        return f;
    // Facing North: the text is on the board's -Z side (see shapeBoxes).
    constexpr f32 kLift = 0.004f; // just in front of the board, no z-fighting
    const bool wall = info.shape == BlockShape::WallSign;
    const vec3 north = wall ? vec3(0.5f, 0.5f, 7.0f / 8.0f - kLift) : vec3(0.5f, 0.75f, 3.0f / 8.0f - kLift);
    auto turn = [&](vec3 p) -> vec3 { // same rotation as shapes.cpp, in metres
        switch (info.facing) {
        case Facing::North: return p;
        case Facing::East: return {1.0f - p.z, p.y, p.x};
        case Facing::South: return {1.0f - p.x, p.y, 1.0f - p.z};
        case Facing::West: return {p.z, p.y, 1.0f - p.x};
        }
        return p;
    };
    static constexpr vec3 kNormals[kFacingCount] = {{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
    f.centre = turn(north);
    f.normal = kNormals[static_cast<u32>(info.facing)];
    f.up = vec3(0.0f, 1.0f, 0.0f);
    f.right = glm::cross(-f.normal, f.up); // as a reader in front of the board sees it
    f.size = vec2(0.9f, 0.42f);
    return f;
}

bool SignStore::set(ivec3 voxel, const SignLines& lines) {
    const SignLines clean = sanitizeSignLines(lines);
    if (signLinesEmpty(clean))
        return erase(voxel);
    std::vector<SignText>& list = m_byChunk[chunkOf(voxel)];
    for (SignText& s : list)
        if (s.voxel == voxel) {
            if (s.lines == clean)
                return false;
            s.lines = clean;
            return true;
        }
    list.push_back({voxel, clean});
    ++m_count;
    return true;
}

bool SignStore::erase(ivec3 voxel) {
    auto it = m_byChunk.find(chunkOf(voxel));
    if (it == m_byChunk.end())
        return false;
    const usize n = std::erase_if(it->second, [&](const SignText& s) { return s.voxel == voxel; });
    m_count -= n;
    if (it->second.empty())
        m_byChunk.erase(it);
    return n > 0;
}

const SignLines* SignStore::find(ivec3 voxel) const {
    auto it = m_byChunk.find(chunkOf(voxel));
    if (it == m_byChunk.end())
        return nullptr;
    for (const SignText& s : it->second)
        if (s.voxel == voxel)
            return &s.lines;
    return nullptr;
}

void SignStore::clear() {
    m_byChunk.clear();
    m_count = 0;
}

void SignStore::collectChunk(ChunkCoord c, std::vector<SignText>& out) const {
    auto it = m_byChunk.find(c);
    if (it != m_byChunk.end())
        out.insert(out.end(), it->second.begin(), it->second.end());
}

void SignStore::eraseChunk(ChunkCoord c) {
    auto it = m_byChunk.find(c);
    if (it == m_byChunk.end())
        return;
    m_count -= it->second.size();
    m_byChunk.erase(it);
}

std::vector<SignText> SignStore::all() const {
    std::vector<SignText> out;
    out.reserve(m_count);
    for (const auto& [c, list] : m_byChunk)
        out.insert(out.end(), list.begin(), list.end());
    return out;
}

// ---- save file -------------------------------------------------------------
// "DCSG" u32 version, u32 count, then per sign: 3 x i32 voxel, kSignLines x
// (u8 length, bytes). Little-endian.

namespace {
constexpr u32 kMagic = 0x47534344u; // "DCSG"
constexpr u32 kVersion = 1;

void put32(std::vector<std::byte>& out, u32 v) {
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<std::byte>((v >> (8 * i)) & 0xFFu));
}
} // namespace

std::vector<std::byte> encodeSigns(std::span<const SignText> signs) {
    std::vector<std::byte> out;
    put32(out, kMagic);
    put32(out, kVersion);
    put32(out, static_cast<u32>(signs.size()));
    for (const SignText& s : signs) {
        put32(out, static_cast<u32>(s.voxel.x));
        put32(out, static_cast<u32>(s.voxel.y));
        put32(out, static_cast<u32>(s.voxel.z));
        const SignLines clean = sanitizeSignLines(s.lines);
        for (const std::string& line : clean) {
            out.push_back(static_cast<std::byte>(line.size()));
            for (char c : line)
                out.push_back(static_cast<std::byte>(c));
        }
    }
    return out;
}

std::optional<std::vector<SignText>> decodeSigns(std::span<const std::byte> bytes) {
    usize at = 0;
    auto get32 = [&](u32& v) {
        if (bytes.size() - at < 4)
            return false;
        v = 0;
        for (int i = 0; i < 4; ++i)
            v |= static_cast<u32>(bytes[at++]) << (8 * i);
        return true;
    };
    u32 magic = 0, version = 0, count = 0;
    if (!get32(magic) || !get32(version) || !get32(count) || magic != kMagic || version != kVersion)
        return std::nullopt;
    if (count > (bytes.size() - at) / 16) // each sign takes at least 16 bytes
        return std::nullopt;
    std::vector<SignText> out;
    out.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        SignText s;
        u32 x = 0, y = 0, z = 0;
        if (!get32(x) || !get32(y) || !get32(z))
            return std::nullopt;
        s.voxel = ivec3(static_cast<i32>(x), static_cast<i32>(y), static_cast<i32>(z));
        for (std::string& line : s.lines) {
            if (at >= bytes.size())
                return std::nullopt;
            const auto n = static_cast<usize>(bytes[at++]);
            if (bytes.size() - at < n)
                return std::nullopt;
            line.assign(reinterpret_cast<const char*>(bytes.data() + at), n);
            at += n;
        }
        s.lines = sanitizeSignLines(s.lines);
        out.push_back(std::move(s));
    }
    if (at != bytes.size())
        return std::nullopt;
    return out;
}

} // namespace dc::world
