#include "dc/sim/commands.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace dc::sim {
namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool equalsNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (usize i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i]))
            return false;
    return true;
}

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        c = lower(c);
    return out;
}

} // namespace

void CommandRegistry::add(CommandInfo info, CommandHandler handler) {
    info.name = lowered(info.name);
    for (std::string& a : info.aliases)
        a = lowered(a);
    std::erase_if(m_entries, [&](const Entry& e) { return e.info.name == info.name; });
    m_entries.push_back({std::move(info), std::move(handler)});
}

const CommandInfo* CommandRegistry::find(std::string_view name) const {
    for (const Entry& e : m_entries)
        if (equalsNoCase(e.info.name, name))
            return &e.info;
    for (const Entry& e : m_entries)
        for (const std::string& a : e.info.aliases)
            if (equalsNoCase(a, name))
                return &e.info;
    return nullptr;
}

const CommandHandler* CommandRegistry::handler(std::string_view name) const {
    const CommandInfo* info = find(name);
    if (!info)
        return nullptr;
    for (const Entry& e : m_entries)
        if (&e.info == info)
            return &e.handler;
    return nullptr;
}

std::vector<const CommandInfo*> CommandRegistry::list() const {
    std::vector<const CommandInfo*> out;
    out.reserve(m_entries.size());
    for (const Entry& e : m_entries)
        out.push_back(&e.info);
    std::sort(out.begin(), out.end(), [](const CommandInfo* a, const CommandInfo* b) { return a->name < b->name; });
    return out;
}

std::vector<std::string_view> splitCommandWords(std::string_view text) {
    std::vector<std::string_view> words;
    usize i = 0;
    while (i < text.size()) {
        while (i < text.size() && text[i] == ' ')
            ++i;
        if (i >= text.size())
            break;
        if (text[i] == '"') {
            const usize start = ++i;
            while (i < text.size() && text[i] != '"')
                ++i;
            words.push_back(text.substr(start, i - start));
            if (i < text.size())
                ++i; // closing quote
            continue;
        }
        const usize start = i;
        while (i < text.size() && text[i] != ' ')
            ++i;
        words.push_back(text.substr(start, i - start));
    }
    return words;
}

std::optional<f32> parseCoordinate(std::string_view word, f32 base) {
    bool relative = false;
    if (!word.empty() && word[0] == '~') {
        relative = true;
        word.remove_prefix(1);
        if (word.empty())
            return base;
    }
    if (word.empty())
        return std::nullopt;
    if (word[0] == '+')
        word.remove_prefix(1);
    f32 v = 0.0f;
    const char* end = word.data() + word.size();
    const auto [ptr, ec] = std::from_chars(word.data(), end, v);
    if (ec != std::errc{} || ptr != end || !std::isfinite(v) || std::abs(v) > 3.0e7f)
        return std::nullopt;
    return relative ? base + v : v;
}

std::optional<i32> parseInteger(std::string_view word) {
    if (!word.empty() && word[0] == '+')
        word.remove_prefix(1);
    i32 v = 0;
    const char* end = word.data() + word.size();
    const auto [ptr, ec] = std::from_chars(word.data(), end, v);
    if (word.empty() || ec != std::errc{} || ptr != end)
        return std::nullopt;
    return v;
}

} // namespace dc::sim
