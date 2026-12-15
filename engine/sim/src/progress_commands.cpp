// Game mode, advancement and statistics commands (workstream Q2).
//
//   /gamemode <survival|creative|spectator> [player]      cheat
//   /advancement grant|revoke <player> <name|everything>  cheat
//   /advancement [player]                                  earned count and the latest
//   /stats [player] [prefix]                               headline statistics, or every stat with a prefix
#include <algorithm>
#include <format>

#include "builtin_commands.hpp"
#include "dc/sim/sim.hpp"

namespace dc::sim {
namespace {

// "12.3 km", "850 m".
std::string distance(u64 cm) {
    if (cm >= 100000)
        return std::format("{:.1f} km", static_cast<f64>(cm) / 100000.0);
    return std::format("{} m", cm / 100);
}

// "2 h 05 min", "7 min".
std::string duration(u64 ticks, u32 hz) {
    const u64 minutes = ticks / (static_cast<u64>(hz) * 60u);
    if (minutes >= 60)
        return std::format("{} h {:02} min", minutes / 60, minutes % 60);
    return std::format("{} min", minutes);
}

std::vector<net::PlayerId> targetsOr(const Sim& sim, const CommandContext& c, usize index) {
    return resolveTargets(sim, c.sender, c.args.size() > index ? c.args[index] : std::string_view("@s"));
}

} // namespace

void registerProgressCommands(Sim& sim, CommandRegistry& reg) {
    Sim* s = &sim;

    reg.add({"gamemode", "/gamemode <survival|creative|spectator> [player]", "Change how a player plays", true, {"gm"}},
            [s](CommandContext& c) {
                if (c.args.empty()) {
                    if (const PlayerInfo* p = s->player(c.sender))
                        c.reply(std::format("Your game mode is {}", world::gameModeName(p->mode)));
                    else
                        c.error("Usage: /gamemode <survival|creative|spectator> [player]");
                    return;
                }
                const std::optional<world::GameMode> mode = world::parseGameMode(c.args[0]);
                if (!mode) {
                    c.error(std::format("Unknown game mode {}: use survival, creative or spectator", c.args[0]));
                    return;
                }
                const std::vector<net::PlayerId> who = targetsOr(*s, c, 1);
                if (who.empty()) {
                    c.error("No such player");
                    return;
                }
                for (net::PlayerId id : who)
                    s->setGameMode(id, *mode);
                c.reply(std::format("Set {} to {} mode", targetNames(*s, who), world::gameModeName(*mode)));
            });

    reg.add({"advancement", "/advancement [player] | /advancement grant|revoke <player> <name|everything>",
             "Show, grant or take back advancements", false, {"advancements"}},
            [s](CommandContext& c) {
                const items::AdvancementBook* book = s->config().advancements.get();
                const bool change = !c.args.empty() && (c.args[0] == "grant" || c.args[0] == "revoke");
                if (!change) {
                    const std::vector<net::PlayerId> who = targetsOr(*s, c, 0);
                    const PlayerInfo* p = who.empty() ? nullptr : s->player(who.front());
                    if (!p) {
                        c.error("No such player");
                        return;
                    }
                    const usize total = book ? book->size() : 0;
                    std::string line = std::format("{} has {} of {} advancements", p->name, p->advancements.size(), total);
                    if (book && !p->advancements.empty())
                        if (const items::Advancement* a = book->find(p->advancements.back()))
                            line += std::format(" (latest: {})", a->title);
                    c.reply(std::move(line));
                    return;
                }
                if (!s->cheatsAllowed() && c.sender != net::kInvalidPlayer) {
                    c.error("Granting advancements needs cheats on");
                    return;
                }
                if (c.args.size() < 3 || !book) {
                    c.error("Usage: /advancement grant|revoke <player> <name|everything>");
                    return;
                }
                const std::vector<net::PlayerId> who = resolveTargets(*s, c.sender, c.args[1]);
                if (who.empty()) {
                    c.error("No such player");
                    return;
                }
                const bool grant = c.args[0] == "grant";
                const bool everything = c.args[2] == "everything";
                if (!everything && !book->find(c.args[2])) {
                    c.error(std::format("Unknown advancement {}", c.args[2]));
                    return;
                }
                u32 changed = 0;
                for (net::PlayerId id : who) {
                    if (!everything) {
                        changed += grant ? s->grantAdvancement(id, c.args[2]) : s->revokeAdvancement(id, c.args[2]);
                        continue;
                    }
                    // File order puts parents first; revoke children first.
                    const std::span<const items::Advancement> all = book->all();
                    if (grant)
                        for (const items::Advancement& a : all)
                            changed += s->grantAdvancement(id, a.name);
                    else
                        for (auto it = all.rbegin(); it != all.rend(); ++it)
                            changed += s->revokeAdvancement(id, it->name);
                }
                if (changed == 0) {
                    c.error(grant ? "Nothing to grant (already earned, or its parent isn't)" : "Nothing to take back");
                    return;
                }
                c.reply(std::format("{} {} advancement(s) {} {}", grant ? "Granted" : "Took back", changed,
                                    grant ? "to" : "from", targetNames(*s, who)));
            });

    reg.add({"stats", "/stats [player] [prefix]", "Show statistics (all with a prefix, like mined.)", false,
             {"statistics"}},
            [s](CommandContext& c) {
                const std::vector<net::PlayerId> who = targetsOr(*s, c, 0);
                const PlayerInfo* p = who.empty() ? nullptr : s->player(who.front());
                if (!p) {
                    c.error("No such player");
                    return;
                }
                const items::PlayerStats& st = p->stats;
                if (c.args.size() >= 2) {
                    const std::string_view prefix = c.args[1];
                    std::vector<std::pair<std::string_view, u64>> rows;
                    for (const auto& [key, value] : st.values())
                        if (key.starts_with(prefix))
                            rows.emplace_back(key, value);
                    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
                    if (rows.empty()) {
                        c.reply(std::format("No statistics starting with {}", prefix));
                        return;
                    }
                    std::string line = std::format("{}:", p->name);
                    for (usize i = 0; i < std::min<usize>(rows.size(), 12); ++i)
                        line += std::format(" {}={}", rows[i].first, rows[i].second);
                    c.reply(std::move(line));
                    return;
                }
                const u32 hz = s->config().tickRateHz;
                c.reply(std::format("{}: played {}, walked {}, swam {}, flew {}", p->name, duration(st.get("play_time"), hz),
                                    distance(st.sum("walk_cm|sprint_cm")), distance(st.get("swim_cm")),
                                    distance(st.get("fly_cm"))));
                c.reply(std::format("Mined {} blocks, placed {}, crafted {} items, killed {} creatures, died {} times",
                                    st.sum("mined.*"), st.sum("placed.*"), st.sum("crafted.*"), st.get("mob_kills"),
                                    st.get("deaths")));
            });
}

} // namespace dc::sim
