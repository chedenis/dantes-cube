#pragma once
// Saved worlds for the world list: each is a folder under the saves directory
// holding the server's region files plus world.dcw, a "key = value" file
// with the name and the generation options chosen on the Create World screen
// (seed, game mode, biomes, towns, creatures, terrain knobs). Loading a world
// rebuilds the same SimConfig from it, so it always generates the same terrain.
//
// Older worlds made before the menu (no world.dcw) still show up, named after
// their folder, with the default options.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/rules.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::game {

// Hardcore: survival on Hard with one life (dying makes you a spectator).
enum class GameMode : u8 { Survival, Creative, Hardcore };

struct WorldOptions {
    std::string name = "New World";
    u64 seed = 0;
    GameMode mode = GameMode::Survival;
    bool towns = true;
    bool structures = true;       // dungeons, mineshafts, ruins, catacombs (docs/structures.md)
    bool creatures = true;
    bool nature = true;           // trees, flowers, tall grass, gravel and clay pockets
    // Starting values for the server; afterwards the world's rules.dcr (changed
    // with /difficulty and /gamerule) is what counts.
    world::Difficulty difficulty = world::Difficulty::Normal;
    bool cheats = false;          // chat commands like /give and /tp
    worldgen::GeneratorParams generator; // biomes on/off, terrain, caves, ores, water, lava
};

struct WorldEntry {
    std::filesystem::path dir;
    WorldOptions options;
    i64 lastPlayed = 0;           // seconds since the Unix epoch (the folder's newest file)
    bool hasMeta = false;         // false: a pre-menu world, options are defaults
};

// Text form of world.dcw.
std::string serializeWorldOptions(const WorldOptions& o);
WorldOptions parseWorldOptions(std::string_view text);

// Worlds under `savesDir`, most recently played first. A folder counts as a
// world when it has world.dcw or the server's metadata file.
std::vector<WorldEntry> listWorlds(const std::filesystem::path& savesDir);

// A new, unused folder under savesDir for a world called `name` (file-system
// safe characters only; "(2)", "(3)" ... when taken). Does not create it.
std::filesystem::path newWorldFolder(const std::filesystem::path& savesDir, std::string_view name);

bool writeWorldOptions(const std::filesystem::path& worldDir, const WorldOptions& o);
std::optional<WorldOptions> readWorldOptions(const std::filesystem::path& worldDir);

// Deletes a world folder. Refuses anything that is not a direct child of savesDir.
bool deleteWorld(const std::filesystem::path& savesDir, const std::filesystem::path& worldDir);

// Seed from text: a number is used as is, anything else is hashed (so
// "dragons" is a seed too); empty = a fresh random seed.
u64 seedFromText(std::string_view text);

} // namespace dc::game
