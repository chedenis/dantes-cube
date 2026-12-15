#include "worlds.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <format>
#include <random>

#include "dc/core/file.hpp"
#include "dc/core/hash.hpp"
#include "dc/core/log.hpp"

namespace dc::game {
namespace {

namespace stdfs = std::filesystem;

constexpr const char* kOptionsFile = "world.dcw";
constexpr const char* kServerMeta = "world.meta";

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
        s.remove_suffix(1);
    return s;
}

template <class T> bool parseNum(std::string_view s, T& out) {
    T v{};
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size())
        return false;
    out = v;
    return true;
}

bool parseBool(std::string_view s, bool& out) {
    if (s == "true" || s == "1") {
        out = true;
        return true;
    }
    if (s == "false" || s == "0") {
        out = false;
        return true;
    }
    return false;
}

i64 newestWrite(const stdfs::path& dir) {
    std::error_code ec;
    stdfs::file_time_type newest{};
    for (const auto& e : stdfs::directory_iterator(dir, ec)) {
        const auto t = e.last_write_time(ec);
        if (!ec && t > newest)
            newest = t;
    }
    // file_clock -> system_clock without clock_cast (not in every standard library yet).
    const auto age = stdfs::file_time_type::clock::now() - newest;
    const auto sys = std::chrono::system_clock::now() - std::chrono::duration_cast<std::chrono::system_clock::duration>(age);
    return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

} // namespace

std::string serializeWorldOptions(const WorldOptions& o) {
    const worldgen::GeneratorParams& g = o.generator;
    std::string s = "# Dante's Cube world (written by the Create World screen)\n";
    auto line = [&](std::string_view k, const std::string& v) { s += std::format("{} = {}\n", k, v); };
    auto b = [](bool v) { return std::string(v ? "true" : "false"); };
    line("name", o.name);
    line("seed", std::to_string(o.seed));
    line("mode", o.mode == GameMode::Creative ? "creative" : o.mode == GameMode::Hardcore ? "hardcore" : "survival");
    line("towns", b(o.towns));
    line("structures", b(o.structures));
    line("creatures", b(o.creatures));
    line("nature", b(o.nature));
    line("difficulty", std::string(world::difficultyName(o.difficulty)));
    line("cheats", b(o.cheats));
    line("biomes", b(g.biomes));
    line("biome_scale", std::format("{}", g.biomeScale));
    line("surface_amplitude", std::to_string(g.surfaceAmplitude));
    line("mountain_height", std::to_string(g.mountainHeight));
    line("cave_density", std::format("{}", g.caveDensity));
    line("ore_density", std::format("{}", g.oreDensity));
    line("lake_density", std::format("{}", g.lakeDensity));
    line("lava_pool_density", std::format("{}", g.lavaPoolDensity));
    line("seaweed_density", std::format("{}", g.seaweedDensity));
    line("coral_density", std::format("{}", g.coralDensity));
    line("sea_level", std::to_string(g.seaLevel));
    return s;
}

WorldOptions parseWorldOptions(std::string_view text) {
    WorldOptions o;
    worldgen::GeneratorParams& g = o.generator;
    usize pos = 0;
    while (pos < text.size()) {
        usize end = text.find('\n', pos);
        if (end == std::string_view::npos)
            end = text.size();
        const std::string_view raw = trim(text.substr(pos, end - pos));
        pos = end + 1;
        if (raw.empty() || raw.front() == '#')
            continue;
        const usize eq = raw.find('=');
        if (eq == std::string_view::npos)
            continue;
        const std::string_view k = trim(raw.substr(0, eq)), v = trim(raw.substr(eq + 1));
        bool ok = true;
        if (k == "name") o.name = std::string(v);
        else if (k == "seed") ok = parseNum(v, o.seed);
        else if (k == "mode") o.mode = v == "creative" ? GameMode::Creative : v == "hardcore" ? GameMode::Hardcore : GameMode::Survival;
        else if (k == "towns") ok = parseBool(v, o.towns);
        else if (k == "structures") ok = parseBool(v, o.structures);
        else if (k == "creatures") ok = parseBool(v, o.creatures);
        else if (k == "nature") ok = parseBool(v, o.nature);
        else if (k == "difficulty") {
            const auto d = world::parseDifficulty(v);
            ok = d.has_value();
            if (d)
                o.difficulty = *d;
        }
        else if (k == "cheats") ok = parseBool(v, o.cheats);
        else if (k == "biomes") ok = parseBool(v, g.biomes);
        else if (k == "biome_scale") ok = parseNum(v, g.biomeScale);
        else if (k == "surface_amplitude") ok = parseNum(v, g.surfaceAmplitude);
        else if (k == "mountain_height") ok = parseNum(v, g.mountainHeight);
        else if (k == "cave_density") ok = parseNum(v, g.caveDensity);
        else if (k == "ore_density") ok = parseNum(v, g.oreDensity);
        else if (k == "lake_density") ok = parseNum(v, g.lakeDensity);
        else if (k == "lava_pool_density") ok = parseNum(v, g.lavaPoolDensity);
        else if (k == "seaweed_density") ok = parseNum(v, g.seaweedDensity);
        else if (k == "coral_density") ok = parseNum(v, g.coralDensity);
        else if (k == "sea_level") ok = parseNum(v, g.seaLevel);
        if (!ok)
            DC_LOG_WARN("worlds: ignoring bad value '{}' for '{}'", v, k);
    }
    return o;
}

std::optional<WorldOptions> readWorldOptions(const stdfs::path& worldDir) {
    const std::optional<std::string> text = fs::readText(worldDir / kOptionsFile);
    if (!text)
        return std::nullopt;
    return parseWorldOptions(*text);
}

bool writeWorldOptions(const stdfs::path& worldDir, const WorldOptions& o) {
    std::error_code ec;
    stdfs::create_directories(worldDir, ec);
    return fs::writeTextAtomic(worldDir / kOptionsFile, serializeWorldOptions(o));
}

std::vector<WorldEntry> listWorlds(const stdfs::path& savesDir) {
    std::vector<WorldEntry> out;
    std::error_code ec;
    for (const auto& e : stdfs::directory_iterator(savesDir, ec)) {
        if (!e.is_directory(ec))
            continue;
        const stdfs::path dir = e.path();
        WorldEntry w;
        w.dir = dir;
        if (std::optional<WorldOptions> o = readWorldOptions(dir)) {
            w.options = std::move(*o);
            w.hasMeta = true;
        } else if (stdfs::exists(dir / kServerMeta, ec)) {
            w.options.name = dir.filename().string();
        } else {
            continue;
        }
        w.lastPlayed = newestWrite(dir);
        out.push_back(std::move(w));
    }
    std::sort(out.begin(), out.end(), [](const WorldEntry& a, const WorldEntry& b) {
        return a.lastPlayed != b.lastPlayed ? a.lastPlayed > b.lastPlayed : a.options.name < b.options.name;
    });
    return out;
}

stdfs::path newWorldFolder(const stdfs::path& savesDir, std::string_view name) {
    std::string base;
    for (char c : name) {
        const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                          c == '_' || c == ' ';
        base += safe ? c : '_';
    }
    while (!base.empty() && (base.back() == ' ' || base.back() == '.'))
        base.pop_back();
    while (!base.empty() && base.front() == ' ')
        base.erase(base.begin());
    if (base.empty())
        base = "World";
    std::error_code ec;
    stdfs::path p = savesDir / base;
    for (u32 n = 2; stdfs::exists(p, ec); ++n)
        p = savesDir / std::format("{} ({})", base, n);
    return p;
}

bool deleteWorld(const stdfs::path& savesDir, const stdfs::path& worldDir) {
    std::error_code ec;
    const stdfs::path saves = stdfs::weakly_canonical(savesDir, ec);
    const stdfs::path world = stdfs::weakly_canonical(worldDir, ec);
    if (ec || world.parent_path() != saves || world == saves) {
        DC_LOG_ERROR("worlds: refusing to delete {} (not a world in {})", worldDir.string(), savesDir.string());
        return false;
    }
    stdfs::remove_all(world, ec);
    if (ec)
        DC_LOG_ERROR("worlds: could not delete {}: {}", world.string(), ec.message());
    return !ec;
}

u64 seedFromText(std::string_view text) {
    text = trim(text);
    if (text.empty()) {
        std::random_device rd;
        return (static_cast<u64>(rd()) << 32) ^ rd() ^
               static_cast<u64>(std::chrono::steady_clock::now().time_since_epoch().count());
    }
    u64 v = 0;
    bool negative = false;
    std::string_view digits = text;
    if (digits.front() == '-') {
        negative = true;
        digits.remove_prefix(1);
    }
    if (!digits.empty() && parseNum(digits, v))
        return negative ? ~v + 1 : v;
    u64 h = 0xDA17E5C0BEull;
    for (char c : text)
        h = hashCombine(h, static_cast<u8>(c));
    return h;
}

} // namespace dc::game
