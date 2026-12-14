#pragma once
// Chat commands (frozen interface). A chat line starting with '/' runs a
// command on the server: Sim::runCommand splits it into words, finds the
// command by name or alias and calls its handler, which answers through the
// context (Feedback / Error chat to the sender). Cheat commands (/give, /tp,
// /time, /gamerule, /difficulty, /kill ...) need SimConfig::cheats; the
// server console (sender kInvalidPlayer) may always run them.
//
// Modules add their own commands to Sim::commands() (day/night adds /time).

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/net/protocol.hpp"

namespace dc::sim {

class Sim;

struct CommandContext {
    Sim& sim;
    net::PlayerId sender = net::kInvalidPlayer; // kInvalidPlayer = server console
    std::string_view name;                      // as typed (could be an alias)
    std::span<const std::string_view> args;     // words after the name
    std::string_view rest;                      // the raw text after the name (for /say, /me, /msg)
    std::vector<std::string> replies;           // Feedback lines, in order
    std::vector<std::string> errors;            // Error lines, in order

    void reply(std::string text) { replies.push_back(std::move(text)); }
    void error(std::string text) { errors.push_back(std::move(text)); }
};

using CommandHandler = std::function<void(CommandContext&)>;

struct CommandInfo {
    std::string name;                 // lower case, no slash
    std::string usage;                // "/tp <x> <y> <z> | /tp <player> [target]"
    std::string help;                 // one line for /help
    bool cheat = false;               // needs SimConfig::cheats (or the console)
    std::vector<std::string> aliases; // other names ("tell", "w" for msg)
};

class CommandRegistry {
public:
    // Adds or replaces a command (and its aliases).
    void add(CommandInfo info, CommandHandler handler);
    // By name or alias, case-insensitive; null if unknown.
    const CommandInfo* find(std::string_view name) const;
    const CommandHandler* handler(std::string_view name) const;
    // Every command, sorted by name.
    std::vector<const CommandInfo*> list() const;

private:
    struct Entry {
        CommandInfo info;
        CommandHandler handler;
    };
    std::vector<Entry> m_entries;
};

// What a command run produced (also sent to the sender as chat).
struct CommandResult {
    bool ok = false;                  // the command exists, was allowed, and reported no error
    std::vector<std::string> replies;
    std::vector<std::string> errors;
};

// Splits on spaces; "double quotes" keep spaces inside one word.
std::vector<std::string_view> splitCommandWords(std::string_view text);
// A coordinate: a number, "~" (base) or "~n" (base + n).
std::optional<f32> parseCoordinate(std::string_view word, f32 base);
std::optional<i32> parseInteger(std::string_view word);

} // namespace dc::sim
