#pragma once
// Player progress (frozen interface, workstream Q2): statistics and
// advancements. Pure data shared by the server (which counts and awards) and
// the client (statistics and advancements screens), so it lives in `items`
// next to the other data-driven content.
//
// Statistics are named counters per player. Every module bumps its own with
// Sim::addStat; names are lower case, per-thing counters put the block, item,
// creature or biome name after a dot:
//
//     play_time            ticks in the world            time_since_death  ticks
//     walk_cm sprint_cm swim_cm fly_cm climb_cm fall_cm  distance, centimetres
//     jumps deaths damage_taken damage_dealt mob_kills player_kills
//     max_depth            deepest the feet have been, metres below y = 0 (a maximum, not a sum)
//     sleep trades bred tamed enchanted brewed            (their workstreams bump these)
//     mined.<block>  placed.<block>  crafted.<item>  obtained.<item>  dropped.<item>
//     eaten.<item>  broken.<item>  killed.<creature>  killed_by.<creature or cause>  visited.<biome>
//
// obtained.<item> counts every item that enters a player's inventory, however
// it got there (pickup, crafting, a furnace, a trade, /give), so "have an X"
// advancements need nothing from the module that hands X out.
//
// Advancements come from a text file (game/assets/data/advancements.dca),
// loaded the same way by client and server and referred to by name:
//
//     [advancement stone_age]
//     title = Stone Age
//     text = Mine stone with your new pickaxe
//     parent = root               # tree position; omitted for a root
//     icon = cobblestone          # item name for the screen
//     frame = task                # task | goal | challenge
//     need = mined.stone 1        # every `need` must hold ...
//     need = mined.deepstone|mined.stone 10   # ... '|' sums several stats
//     need = killed.* 1           # a trailing '*' sums every stat with that prefix
//     hidden = true               # not shown until earned
//
// A player earns an advancement once every `need` is met and its parent is earned.

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/rules.hpp"

namespace dc::items {

class PlayerStats {
public:
    void add(std::string_view key, u64 amount = 1);
    // Keeps the larger of the stored value and `value` (max_depth).
    void raise(std::string_view key, u64 value);
    void set(std::string_view key, u64 value);
    u64 get(std::string_view key) const;
    // Sum over "a|b|c" alternatives; an alternative ending in '*' sums every
    // key with that prefix ("killed.*").
    u64 sum(std::string_view pattern) const;
    bool empty() const { return m_values.empty(); }
    void clear() { m_values.clear(); }
    // Every counter, sorted by name.
    const std::map<std::string, u64, std::less<>>& values() const { return m_values; }
    bool operator==(const PlayerStats&) const = default;

private:
    std::map<std::string, u64, std::less<>> m_values;
};

enum class AdvancementFrame : u8 { Task = 0, Goal, Challenge };

struct AdvancementNeed {
    std::string stats; // a PlayerStats::sum pattern
    u64 amount = 1;
};

struct Advancement {
    std::string name;   // id in files, commands and on the wire
    std::string title;
    std::string text;   // one line describing what to do
    std::string parent; // empty = a root
    std::string icon;   // item name (may be empty)
    AdvancementFrame frame = AdvancementFrame::Task;
    bool hidden = false;
    std::vector<AdvancementNeed> needs;
};

class AdvancementBook {
public:
    // In file order (parents always come before their children).
    std::span<const Advancement> all() const { return m_list; }
    const Advancement* find(std::string_view name) const;
    usize size() const { return m_list.size(); }

    // Whether every need holds for these stats (the parent is not checked).
    static bool needsMet(const Advancement& a, const PlayerStats& stats);
    // 0..1: the average over needs of min(1, sum / amount), for progress bars.
    static f32 progress(const Advancement& a, const PlayerStats& stats);

    // Advancements whose needs hold and whose parent is in `earned` (or that
    // have none), that are not in `earned` yet. A chain met at once comes
    // back whole, parents first.
    std::vector<const Advancement*> newlyEarned(const PlayerStats& stats, std::span<const std::string> earned) const;

    void add(Advancement a); // parsers and tests

private:
    std::vector<Advancement> m_list;
};

struct AdvancementLoadResult {
    std::vector<std::string> errors; // "line N: ..."; the book holds what parsed
    bool ok() const { return errors.empty(); }
};

// Parses the advancement file format above. A parent must be defined earlier
// in the file; names must be unique.
AdvancementLoadResult parseAdvancements(std::string_view text, AdvancementBook& out);

// Saved progress per player (progress.dcp in the world folder), by name:
//
//     dcprogress 1
//     player Dante
//     mode survival
//     stat mined.stone 12
//     adv stone_age
//     end
struct SavedProgress {
    std::string name;
    world::GameMode mode = world::GameMode::Survival;
    PlayerStats stats;
    std::vector<std::string> advancements; // earned, in the order earned
    bool operator==(const SavedProgress&) const = default;
};

std::string encodeSavedProgress(std::span<const SavedProgress> players);
std::vector<SavedProgress> decodeSavedProgress(std::string_view text, std::vector<std::string>* warnings = nullptr);

} // namespace dc::items
