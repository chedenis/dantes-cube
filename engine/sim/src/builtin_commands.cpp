// Built-in chat commands (workstream Q1): help, list, msg, me, seed,
// difficulty, gamerule, give, tp, kill, clear, summon, say.
#include "builtin_commands.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "dc/creatures/catalog.hpp"
#include "dc/sim/sim.hpp"

namespace dc::sim {
namespace {

// The text after the first `skip` words of `rest` (keeps the speaker's spacing).
std::string_view textAfterWords(std::string_view rest, usize skip) {
    usize i = 0;
    for (usize w = 0; w < skip; ++w) {
        while (i < rest.size() && rest[i] == ' ')
            ++i;
        if (i < rest.size() && rest[i] == '"') {
            ++i;
            while (i < rest.size() && rest[i] != '"')
                ++i;
            if (i < rest.size())
                ++i;
        } else {
            while (i < rest.size() && rest[i] != ' ')
                ++i;
        }
    }
    while (i < rest.size() && rest[i] == ' ')
        ++i;
    return rest.substr(i);
}

std::string nameOf(const Sim& sim, net::PlayerId id) {
    if (const PlayerInfo* p = sim.player(id))
        return p->name;
    return "Server";
}

bool isNumberLike(std::string_view w) {
    return !w.empty() && (w[0] == '~' || w[0] == '-' || w[0] == '+' || (w[0] >= '0' && w[0] <= '9') || w[0] == '.');
}

std::optional<vec3> parsePosition(std::span<const std::string_view> args, usize at, vec3 base) {
    if (args.size() < at + 3)
        return std::nullopt;
    const std::optional<f32> x = parseCoordinate(args[at], base.x);
    const std::optional<f32> y = parseCoordinate(args[at + 1], base.y);
    const std::optional<f32> z = parseCoordinate(args[at + 2], base.z);
    if (!x || !y || !z)
        return std::nullopt;
    return vec3(*x, *y, *z);
}

vec3 senderFeet(const Sim& sim, net::PlayerId sender) {
    if (const PlayerInfo* p = sim.player(sender))
        return p->move.position;
    return vec3(0.0f);
}

} // namespace

// Player selectors: a name, @s (yourself), @p (nearest player), @a (everyone),
// @r (someone at random). Empty when nothing matches.
std::vector<net::PlayerId> resolveTargets(const Sim& sim, net::PlayerId sender, std::string_view word) {
    std::vector<net::PlayerId> out;
    const std::span<const PlayerInfo> players = sim.players();
    if (word == "@s") {
        if (sim.player(sender))
            out.push_back(sender);
    } else if (word == "@a") {
        for (const PlayerInfo& p : players)
            out.push_back(p.id);
    } else if (word == "@p") {
        const PlayerInfo* me = sim.player(sender);
        const PlayerInfo* best = nullptr;
        f32 bestD = 0.0f;
        for (const PlayerInfo& p : players) {
            const f32 d = me ? glm::distance(p.move.position, me->move.position) : 0.0f;
            if (!best || d < bestD) {
                best = &p;
                bestD = d;
            }
        }
        if (best)
            out.push_back(best->id);
    } else if (word == "@r") {
        if (!players.empty())
            out.push_back(players[(sim.currentTick() * 2654435761u) % players.size()].id);
    } else if (const PlayerInfo* p = sim.findPlayer(word)) {
        out.push_back(p->id);
    }
    return out;
}

std::string targetNames(const Sim& sim, std::span<const net::PlayerId> ids) {
    if (ids.size() > 3)
        return std::format("{} players", ids.size());
    std::string out;
    for (net::PlayerId id : ids) {
        if (!out.empty())
            out += ", ";
        out += nameOf(sim, id);
    }
    return out;
}

void registerBuiltinCommands(Sim& sim, CommandRegistry& reg, BuiltinHooks hooks) {
    Sim* s = &sim;

    reg.add({"help", "/help [command]", "List commands, or show how to use one", false, {"?"}},
            [s](CommandContext& c) {
                if (!c.args.empty()) {
                    const std::string_view name = c.args[0].starts_with('/') ? c.args[0].substr(1) : c.args[0];
                    const CommandInfo* info = s->commands().find(name);
                    if (!info) {
                        c.error(std::format("Unknown command: {}", name));
                        return;
                    }
                    c.reply(std::format("{}: {}", info->usage, info->help));
                    return;
                }
                const bool cheats = s->cheatsAllowed() || c.sender == net::kInvalidPlayer;
                std::string line = "Commands:";
                for (const CommandInfo* info : s->commands().list())
                    if (!info->cheat || cheats)
                        line += " /" + info->name;
                c.reply(std::move(line));
                if (!cheats)
                    c.reply("Cheats are off in this world, so /give, /tp and friends are hidden.");
                c.reply("Type /help <command> for details.");
            });

    reg.add({"list", "/list", "Who is playing", false, {"who"}}, [s](CommandContext& c) {
        std::string names;
        for (const PlayerInfo& p : s->players()) {
            if (!names.empty())
                names += ", ";
            names += p.name;
        }
        c.reply(std::format("{} player(s) online: {}", s->players().size(), names));
    });

    reg.add({"msg", "/msg <player> <message>", "Whisper to one player", false, {"tell", "w", "whisper"}},
            [s](CommandContext& c) {
                if (c.args.size() < 2) {
                    c.error("Usage: /msg <player> <message>");
                    return;
                }
                const std::vector<net::PlayerId> to = resolveTargets(*s, c.sender, c.args[0]);
                if (to.empty()) {
                    c.error(std::format("No player called {}", c.args[0]));
                    return;
                }
                const std::string text = net::sanitizeChat(textAfterWords(c.rest, 1));
                for (net::PlayerId id : to) {
                    s->say({net::ChatKind::Whisper, c.sender, id, "", text});
                    if (id != c.sender)
                        c.reply(std::format("You whisper to {}: {}", nameOf(*s, id), text));
                }
            });

    reg.add({"me", "/me <action>", "Describe what you are doing", false, {}}, [s](CommandContext& c) {
        const std::string text = net::sanitizeChat(c.rest);
        if (text.empty()) {
            c.error("Usage: /me <action>");
            return;
        }
        s->say({net::ChatKind::Emote, c.sender, net::kInvalidPlayer, "", text});
    });

    reg.add({"say", "/say <message>", "Announce a message to everyone", true, {}}, [s](CommandContext& c) {
        const std::string text = net::sanitizeChat(c.rest);
        if (text.empty()) {
            c.error("Usage: /say <message>");
            return;
        }
        s->say({net::ChatKind::System, net::kInvalidPlayer, net::kInvalidPlayer, "",
                std::format("[{}] {}", nameOf(*s, c.sender), text)});
    });

    reg.add({"seed", "/seed", "Show the world seed", false, {}}, [s](CommandContext& c) {
        c.reply(std::format("Seed: {}", s->generator().seed().value));
    });

    reg.add({"difficulty", "/difficulty [peaceful|easy|normal|hard]", "Show or change the difficulty", false, {}},
            [s](CommandContext& c) {
                if (c.args.empty()) {
                    c.reply(std::format("The difficulty is {}", world::difficultyName(s->difficulty())));
                    return;
                }
                if (!s->cheatsAllowed() && c.sender != net::kInvalidPlayer) {
                    c.error("Changing the difficulty needs cheats on");
                    return;
                }
                const std::optional<world::Difficulty> d = world::parseDifficulty(c.args[0]);
                if (!d) {
                    c.error(std::format("Unknown difficulty {}: use peaceful, easy, normal or hard", c.args[0]));
                    return;
                }
                if (s->hardcore() && *d != world::Difficulty::Hard) {
                    c.error("A hardcore world is always on hard");
                    return;
                }
                s->setDifficulty(*d);
                c.reply(std::format("The difficulty is now {}", world::difficultyName(*d)));
            });

    reg.add({"gamerule", "/gamerule [rule] [value]", "List, show or change game rules", false, {}},
            [s](CommandContext& c) {
                if (c.args.empty()) {
                    std::string line = "Game rules:";
                    for (std::string_view name : world::gameRuleNames())
                        line += std::format(" {}={}", name, *world::gameRuleValue(s->rules(), name));
                    c.reply(std::move(line));
                    return;
                }
                const std::optional<std::string> value = world::gameRuleValue(s->rules(), c.args[0]);
                if (!value) {
                    c.error(std::format("Unknown game rule: {}", c.args[0]));
                    return;
                }
                if (c.args.size() < 2) {
                    c.reply(std::format("{} is {}", c.args[0], *value));
                    return;
                }
                if (!s->cheatsAllowed() && c.sender != net::kInvalidPlayer) {
                    c.error("Changing game rules needs cheats on");
                    return;
                }
                world::GameRules rules = s->rules();
                if (!world::setGameRule(rules, c.args[0], c.args[1])) {
                    c.error(std::format("Bad value for {}: {}", c.args[0], c.args[1]));
                    return;
                }
                s->setRules(rules);
                c.reply(std::format("{} is now {}", c.args[0], *world::gameRuleValue(rules, c.args[0])));
            });

    reg.add({"give", "/give [player] <item> [count]", "Give items", true, {}}, [s](CommandContext& c) {
        const items::Content* content = s->config().content.get();
        if (!content) {
            c.error("This world has no items");
            return;
        }
        // The player may be left out ("/give torch 16" gives it to you).
        std::vector<net::PlayerId> targets;
        usize at = 0;
        if (!c.args.empty()) {
            targets = resolveTargets(*s, c.sender, c.args[0]);
            if (!targets.empty() && c.args.size() >= 2 && content->items.find(c.args[1]))
                at = 1;
            else if (content->items.find(c.args[0]) && s->player(c.sender))
                targets = {c.sender};
            else if (!targets.empty())
                at = 1;
        }
        if (c.args.size() <= at) {
            c.error("Usage: /give [player] <item> [count]");
            return;
        }
        if (targets.empty()) {
            c.error(std::format("No player called {}", c.args[0]));
            return;
        }
        const std::optional<items::ItemId> item = content->items.find(c.args[at]);
        if (!item || *item == items::kNoItem) {
            c.error(std::format("Unknown item: {}", c.args[at]));
            return;
        }
        i32 count = 1;
        if (c.args.size() > at + 1) {
            const std::optional<i32> n = parseInteger(c.args[at + 1]);
            if (!n || *n < 1 || *n > 64 * 36) {
                c.error(std::format("Bad count: {}", c.args[at + 1]));
                return;
            }
            count = *n;
        }
        const u16 maxStack = std::max<u16>(1, content->items.maxStack(*item));
        for (net::PlayerId id : targets) {
            u32 given = 0;
            for (i32 left = count; left > 0;) {
                const u16 n = static_cast<u16>(std::min<i32>(left, maxStack));
                const u32 missed = s->give(id, {*item, n, 0, 0});
                given += n - missed;
                left -= n;
                if (missed > 0)
                    break; // inventory full
            }
            if (given == 0)
                c.error(std::format("{}'s inventory is full", nameOf(*s, id)));
            else
                c.reply(std::format("Gave {} {} to {}", given, content->items.info(*item).name, nameOf(*s, id)));
        }
    });

    reg.add({"tp", "/tp <x> <y> <z> | /tp <player> | /tp <player> <x> <y> <z> | /tp <player> <player>",
             "Teleport (~ means relative to where you are)", true, {"teleport"}},
            [s](CommandContext& c) {
                const vec3 base = senderFeet(*s, c.sender);
                std::vector<net::PlayerId> who;
                std::optional<vec3> dest;
                std::string destName;
                if (c.args.size() == 3 && isNumberLike(c.args[0])) {
                    who = resolveTargets(*s, c.sender, "@s");
                    dest = parsePosition(c.args, 0, base);
                } else if (c.args.size() == 1) {
                    who = resolveTargets(*s, c.sender, "@s");
                    const std::vector<net::PlayerId> to = resolveTargets(*s, c.sender, c.args[0]);
                    if (!to.empty()) {
                        dest = s->player(to[0])->move.position;
                        destName = nameOf(*s, to[0]);
                    }
                } else if (c.args.size() == 4) {
                    who = resolveTargets(*s, c.sender, c.args[0]);
                    dest = parsePosition(c.args, 1, base);
                } else if (c.args.size() == 2) {
                    who = resolveTargets(*s, c.sender, c.args[0]);
                    const std::vector<net::PlayerId> to = resolveTargets(*s, c.sender, c.args[1]);
                    if (!to.empty()) {
                        dest = s->player(to[0])->move.position;
                        destName = nameOf(*s, to[0]);
                    }
                } else {
                    c.error("Usage: " + s->commands().find("tp")->usage);
                    return;
                }
                if (who.empty()) {
                    c.error("No player to teleport");
                    return;
                }
                if (!dest) {
                    c.error("Bad destination");
                    return;
                }
                for (net::PlayerId id : who)
                    s->teleport(id, *dest);
                if (destName.empty())
                    destName = std::format("{:.1f} {:.1f} {:.1f}", dest->x, dest->y, dest->z);
                c.reply(std::format("Teleported {} to {}", targetNames(*s, who), destName));
            });

    reg.add({"kill", "/kill [player]", "Kill a player (yourself by default)", true, {}},
            [s, hooks](CommandContext& c) {
                const std::vector<net::PlayerId> who =
                    resolveTargets(*s, c.sender, c.args.empty() ? std::string_view("@s") : c.args[0]);
                if (who.empty()) {
                    c.error("No player to kill");
                    return;
                }
                for (net::PlayerId id : who)
                    hooks.kill(id);
                c.reply(std::format("Killed {}", targetNames(*s, who)));
            });

    reg.add({"clear", "/clear [player] [item]", "Empty an inventory (or remove one item)", true, {}},
            [s, hooks](CommandContext& c) {
                const std::vector<net::PlayerId> who =
                    resolveTargets(*s, c.sender, c.args.empty() ? std::string_view("@s") : c.args[0]);
                if (who.empty()) {
                    c.error("No player to clear");
                    return;
                }
                items::ItemId only = items::kNoItem;
                if (c.args.size() >= 2) {
                    const items::Content* content = s->config().content.get();
                    const std::optional<items::ItemId> item = content ? content->items.find(c.args[1]) : std::nullopt;
                    if (!item) {
                        c.error(std::format("Unknown item: {}", c.args[1]));
                        return;
                    }
                    only = *item;
                }
                for (net::PlayerId id : who)
                    c.reply(std::format("Removed {} item(s) from {}", hooks.clear(id, only), nameOf(*s, id)));
            });

    reg.add({"summon", "/summon <creature> [x y z]", "Spawn a creature", true, {}}, [s, hooks](CommandContext& c) {
        if (c.args.empty()) {
            c.error("Usage: /summon <creature> [x y z]");
            return;
        }
        const creatures::Catalog& catalog = s->creatureSystem().catalog();
        const std::optional<creatures::ArchetypeId> a = catalog.find(c.args[0]);
        if (!a) {
            std::string names;
            for (const creatures::ArchetypeDesc& d : catalog.all())
                if (!d.name.empty() && d.name != "none")
                    names += (names.empty() ? "" : ", ") + d.name;
            c.error(std::format("Unknown creature {}. Try: {}", c.args[0], names));
            return;
        }
        vec3 at = senderFeet(*s, c.sender);
        if (c.args.size() >= 4) {
            const std::optional<vec3> p = parsePosition(c.args, 1, at);
            if (!p) {
                c.error("Bad position");
                return;
            }
            at = *p;
        } else if (s->player(c.sender)) {
            // Two metres in front of you.
            const f32 yaw = hooks.yaw(c.sender);
            at += vec3(-std::sin(yaw), 0.0f, -std::cos(yaw)) * 2.0f;
        }
        if (catalog.get(*a).kind == net::EntityKind::Monster && !world::monstersAllowed(s->difficulty())) {
            c.error("Monsters can't exist on Peaceful");
            return;
        }
        s->creatureSystem().spawn(*a, at);
        c.reply(std::format("Summoned {}", catalog.get(*a).name));
    });

}

} // namespace dc::sim
