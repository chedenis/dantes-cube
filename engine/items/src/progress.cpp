#include "dc/items/progress.hpp"

#include <algorithm>
#include <charconv>
#include <format>

namespace dc::items {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
        s.remove_suffix(1);
    return s;
}

std::optional<u64> parseU64(std::string_view v) {
    u64 out = 0;
    const char* end = v.data() + v.size();
    const auto [ptr, ec] = std::from_chars(v.data(), end, out);
    if (v.empty() || ec != std::errc{} || ptr != end)
        return std::nullopt;
    return out;
}

// Splits on spaces/tabs.
std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    usize i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
            ++i;
        const usize start = i;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t')
            ++i;
        if (i > start)
            out.push_back(s.substr(start, i - start));
    }
    return out;
}

template <typename Fn>
void forEachLine(std::string_view text, Fn&& fn) {
    u32 number = 0;
    while (!text.empty()) {
        const usize nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        ++number;
        if (const usize hash = line.find('#'); hash != std::string_view::npos)
            line = line.substr(0, hash);
        line = trim(line);
        if (!line.empty())
            fn(number, line);
    }
}

} // namespace

void PlayerStats::add(std::string_view key, u64 amount) {
    if (amount == 0 || key.empty())
        return;
    auto it = m_values.find(key);
    if (it == m_values.end())
        m_values.emplace(std::string(key), amount);
    else
        it->second += amount;
}

void PlayerStats::raise(std::string_view key, u64 value) {
    if (key.empty())
        return;
    auto it = m_values.find(key);
    if (it == m_values.end()) {
        if (value > 0)
            m_values.emplace(std::string(key), value);
    } else {
        it->second = std::max(it->second, value);
    }
}

void PlayerStats::set(std::string_view key, u64 value) {
    if (key.empty())
        return;
    if (value == 0) {
        if (auto it = m_values.find(key); it != m_values.end())
            m_values.erase(it);
        return;
    }
    auto it = m_values.find(key);
    if (it == m_values.end())
        m_values.emplace(std::string(key), value);
    else
        it->second = value;
}

u64 PlayerStats::get(std::string_view key) const {
    auto it = m_values.find(key);
    return it == m_values.end() ? 0 : it->second;
}

u64 PlayerStats::sum(std::string_view pattern) const {
    u64 total = 0;
    while (true) {
        const usize bar = pattern.find('|');
        const std::string_view alt = trim(pattern.substr(0, bar));
        if (!alt.empty() && alt.back() == '*') {
            const std::string_view prefix = alt.substr(0, alt.size() - 1);
            for (auto it = m_values.lower_bound(prefix); it != m_values.end() && it->first.starts_with(prefix); ++it)
                total += it->second;
        } else if (!alt.empty()) {
            total += get(alt);
        }
        if (bar == std::string_view::npos)
            break;
        pattern.remove_prefix(bar + 1);
    }
    return total;
}

const Advancement* AdvancementBook::find(std::string_view name) const {
    for (const Advancement& a : m_list)
        if (a.name == name)
            return &a;
    return nullptr;
}

bool AdvancementBook::needsMet(const Advancement& a, const PlayerStats& stats) {
    for (const AdvancementNeed& n : a.needs)
        if (stats.sum(n.stats) < n.amount)
            return false;
    return true;
}

f32 AdvancementBook::progress(const Advancement& a, const PlayerStats& stats) {
    if (a.needs.empty())
        return 1.0f;
    f32 total = 0.0f;
    for (const AdvancementNeed& n : a.needs) {
        const u64 have = stats.sum(n.stats);
        total += n.amount == 0 ? 1.0f : std::min(1.0f, static_cast<f32>(have) / static_cast<f32>(n.amount));
    }
    return total / static_cast<f32>(a.needs.size());
}

std::vector<const Advancement*> AdvancementBook::newlyEarned(const PlayerStats& stats,
                                                             std::span<const std::string> earned) const {
    std::vector<const Advancement*> out;
    const auto has = [&](std::string_view name) {
        return std::find(earned.begin(), earned.end(), name) != earned.end() ||
               std::any_of(out.begin(), out.end(), [&](const Advancement* a) { return a->name == name; });
    };
    // File order puts parents first, so one pass finds whole chains.
    for (const Advancement& a : m_list) {
        if (has(a.name))
            continue;
        if (!a.parent.empty() && !has(a.parent))
            continue;
        if (needsMet(a, stats))
            out.push_back(&a);
    }
    return out;
}

void AdvancementBook::add(Advancement a) {
    m_list.push_back(std::move(a));
}

AdvancementLoadResult parseAdvancements(std::string_view text, AdvancementBook& out) {
    AdvancementLoadResult r;
    std::optional<Advancement> current;
    u32 currentLine = 0;
    const auto finish = [&] {
        if (!current)
            return;
        if (current->title.empty())
            current->title = current->name;
        if (!current->parent.empty() && !out.find(current->parent))
            r.errors.push_back(std::format("line {}: advancement {}: parent {} is not defined above it", currentLine,
                                           current->name, current->parent));
        else
            out.add(std::move(*current));
        current.reset();
    };
    forEachLine(text, [&](u32 n, std::string_view line) {
        if (line.front() == '[') {
            finish();
            if (line.back() != ']') {
                r.errors.push_back(std::format("line {}: unclosed section", n));
                return;
            }
            const std::vector<std::string_view> w = words(line.substr(1, line.size() - 2));
            if (w.size() != 2 || w[0] != "advancement") {
                r.errors.push_back(std::format("line {}: expected [advancement <name>]", n));
                return;
            }
            if (out.find(w[1])) {
                r.errors.push_back(std::format("line {}: advancement {} is defined twice", n, w[1]));
                return;
            }
            current = Advancement{};
            current->name = std::string(w[1]);
            currentLine = n;
            return;
        }
        if (!current) {
            r.errors.push_back(std::format("line {}: outside an [advancement] section", n));
            return;
        }
        const usize eq = line.find('=');
        if (eq == std::string_view::npos) {
            r.errors.push_back(std::format("line {}: expected key = value", n));
            return;
        }
        const std::string_view key = trim(line.substr(0, eq));
        const std::string_view value = trim(line.substr(eq + 1));
        if (key == "title") {
            current->title = std::string(value);
        } else if (key == "text") {
            current->text = std::string(value);
        } else if (key == "parent") {
            current->parent = std::string(value);
        } else if (key == "icon") {
            current->icon = std::string(value);
        } else if (key == "hidden") {
            current->hidden = value == "true" || value == "yes" || value == "1";
        } else if (key == "frame") {
            if (value == "task")
                current->frame = AdvancementFrame::Task;
            else if (value == "goal")
                current->frame = AdvancementFrame::Goal;
            else if (value == "challenge")
                current->frame = AdvancementFrame::Challenge;
            else
                r.errors.push_back(std::format("line {}: frame must be task, goal or challenge", n));
        } else if (key == "need") {
            const std::vector<std::string_view> w = words(value);
            const std::optional<u64> amount = w.size() == 2 ? parseU64(w[1]) : std::nullopt;
            if (!amount)
                r.errors.push_back(std::format("line {}: expected need = <stats> <amount>", n));
            else
                current->needs.push_back({std::string(w[0]), *amount});
        } else {
            r.errors.push_back(std::format("line {}: unknown key {}", n, key));
        }
    });
    finish();
    return r;
}

std::string encodeSavedProgress(std::span<const SavedProgress> players) {
    std::string out = "dcprogress 1\n";
    for (const SavedProgress& p : players) {
        out += std::format("player {}\nmode {}\n", p.name, world::gameModeName(p.mode));
        for (const auto& [key, value] : p.stats.values())
            out += std::format("stat {} {}\n", key, value);
        for (const std::string& a : p.advancements)
            out += std::format("adv {}\n", a);
        out += "end\n";
    }
    return out;
}

std::vector<SavedProgress> decodeSavedProgress(std::string_view text, std::vector<std::string>* warnings) {
    std::vector<SavedProgress> out;
    std::optional<SavedProgress> current;
    const auto warn = [&](std::string w) {
        if (warnings)
            warnings->push_back(std::move(w));
    };
    forEachLine(text, [&](u32 n, std::string_view line) {
        const usize sp = line.find(' ');
        const std::string_view key = line.substr(0, sp);
        const std::string_view rest = sp == std::string_view::npos ? std::string_view{} : trim(line.substr(sp + 1));
        if (key == "dcprogress")
            return;
        if (key == "player") {
            if (current)
                out.push_back(std::move(*current));
            current = SavedProgress{};
            current->name = std::string(rest); // names may hold spaces
            return;
        }
        if (!current) {
            warn(std::format("line {}: {} outside a player", n, key));
            return;
        }
        if (key == "end") {
            out.push_back(std::move(*current));
            current.reset();
        } else if (key == "mode") {
            if (auto m = world::parseGameMode(rest))
                current->mode = *m;
            else
                warn(std::format("line {}: unknown game mode {}", n, rest));
        } else if (key == "stat") {
            const std::vector<std::string_view> w = words(rest);
            const std::optional<u64> v = w.size() == 2 ? parseU64(w[1]) : std::nullopt;
            if (v)
                current->stats.set(w[0], *v);
            else
                warn(std::format("line {}: bad stat line", n));
        } else if (key == "adv") {
            if (!rest.empty())
                current->advancements.push_back(std::string(rest));
        } else {
            warn(std::format("line {}: unknown key {}", n, key));
        }
    });
    if (current)
        out.push_back(std::move(*current));
    return out;
}

} // namespace dc::items
