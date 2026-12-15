#pragma once
// Difficulty and game rules (frozen interface). Plain data shared by every
// module that scales or switches gameplay: sim (damage, death, commands),
// creatures (monster spawning), hunger and day/night. The server owns the
// values (SimConfig, changed by /difficulty and /gamerule, saved per world).

#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "dc/core/types.hpp"

namespace dc::world {

// Peaceful: no monsters (existing ones vanish), no hunger drain, health
// regenerates. Easy/Normal/Hard scale what monsters deal and how far
// starvation goes.
enum class Difficulty : u8 { Peaceful = 0, Easy, Normal, Hard };

inline constexpr u32 kDifficultyCount = 4;

std::string_view difficultyName(Difficulty d); // "peaceful", "easy", "normal", "hard"
// Accepts the names, their first letter and 0..3; case-insensitive.
std::optional<Difficulty> parseDifficulty(std::string_view text);

// Damage a monster (melee or its projectile) deals to a player at this
// difficulty, from the archetype's base damage at Normal:
// Peaceful 0, Easy min(base, base / 2 + 1), Normal base, Hard base * 3 / 2.
u16 monsterDamage(Difficulty d, u16 base);
// Whether monsters may exist at all.
bool monstersAllowed(Difficulty d);
// Hunger (workstream D): multiplier on food exhaustion (0 on Peaceful), and
// the health starvation stops at (Easy 10, Normal 1, Hard 0 = can kill).
f32 hungerDrainScale(Difficulty d);
u16 starvationFloor(Difficulty d);
// Peaceful heals 1 point every this many seconds without food.
inline constexpr f32 kPeacefulRegenSeconds = 2.0f;

// How one player plays (workstream Q2). Survival: the normal game. Creative:
// cannot be hurt, may fly, breaks blocks instantly without drops, places
// without spending items and takes any item from the creative palette.
// Spectator: flies through blocks, unseen by other players and ignored by
// creatures; cannot touch the world (no breaking, placing, attacking,
// picking up items or opening containers) and takes no damage. Hardcore
// worlds turn a player who dies into a spectator.
enum class GameMode : u8 { Survival = 0, Creative, Spectator };

inline constexpr u32 kGameModeCount = 3;

std::string_view gameModeName(GameMode m); // "survival", "creative", "spectator"
// Accepts the names, "s", "c", "sp" and 0..2; case-insensitive.
std::optional<GameMode> parseGameMode(std::string_view text);
// Whether players in this mode can be hurt, and whether creatures may target them.
bool canBeHurt(GameMode m);
// Whether the mode may break, place, attack, use items and open containers.
bool touchesWorld(GameMode m);

// Switches and numbers players change with /gamerule. Every rule has a name
// (Minecraft's camelCase spelling) in gameRuleNames(); the sim and other
// modules read the fields directly.
struct GameRules {
    bool keepInventory = false;      // dying keeps the inventory (else it drops where you died)
    bool doMobSpawning = true;       // natural creature and monster spawning
    bool mobLoot = true;             // creatures drop loot when killed
    bool doTileDrops = true;         // broken blocks drop items
    bool fallDamage = true;
    bool drowningDamage = true;
    bool fireDamage = true;          // lava and fire
    bool naturalRegeneration = true; // health refills from a full stomach (hunger, workstream D)
    bool doDaylightCycle = true;     // time of day advances (day/night, workstream G)
    bool pvp = false;                // players can hurt each other
    bool announceAdvancements = true; // chat says when a player earns an advancement (Q2)
    i32 randomTickSpeed = 3;         // growth speed scale, 3 = normal, 0 = nothing grows
    bool operator==(const GameRules&) const = default;
};

std::span<const std::string_view> gameRuleNames();
// The rule's value as text ("true"/"false" or a number); nullopt for an unknown name.
std::optional<std::string> gameRuleValue(const GameRules& rules, std::string_view name);
// Sets a rule from text ("true", "false", "1", "0", "on", "off" or a number).
// Returns false and leaves the rules unchanged for an unknown name or a bad value.
bool setGameRule(GameRules& rules, std::string_view name, std::string_view value);

} // namespace dc::world
