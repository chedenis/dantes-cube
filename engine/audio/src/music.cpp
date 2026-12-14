#include "dc/audio/music.hpp"

#include <algorithm>
#include <charconv>

namespace dc::audio {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
        s.remove_suffix(1);
    return s;
}

// Smoothstep: fades start and end gently instead of with a click of slope.
f32 ease(f32 t) { return t * t * (3.0f - 2.0f * t); }

} // namespace

MusicTable MusicTable::parse(std::string_view text, u32* badLines) {
    MusicTable t;
    u32 bad = 0;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (const size_t hash = line.find('#'); hash != std::string_view::npos)
            line = line.substr(0, hash);
        line = trim(line);
        if (line.empty())
            continue;
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            ++bad;
            continue;
        }
        MusicCue cue;
        cue.zone = std::string(trim(line.substr(0, eq)));
        std::string_view rest = trim(line.substr(eq + 1));
        // An optional gain after the last space, if it parses as a number.
        if (const size_t sp = rest.find_last_of(" \t"); sp != std::string_view::npos) {
            const std::string_view num = rest.substr(sp + 1);
            f32 g = 0.0f;
            const auto [p, ec] = std::from_chars(num.data(), num.data() + num.size(), g);
            if (ec == std::errc{} && p == num.data() + num.size()) {
                cue.gain = std::clamp(g, 0.0f, 1.0f);
                rest = trim(rest.substr(0, sp));
            }
        }
        cue.file = std::string(rest);
        if (cue.zone.empty() || cue.file.empty()) {
            ++bad;
            continue;
        }
        t.set(std::move(cue));
    }
    if (badLines)
        *badLines = bad;
    return t;
}

void MusicTable::set(MusicCue cue) {
    for (MusicCue& c : m_cues)
        if (c.zone == cue.zone) {
            c = std::move(cue);
            return;
        }
    m_cues.push_back(std::move(cue));
}

const MusicCue* MusicTable::find(std::string_view zone) const {
    for (const MusicCue& c : m_cues)
        if (c.zone == zone)
            return &c;
    return nullptr;
}

const MusicCue* MusicTable::resolve(std::string_view zone) const {
    while (!zone.empty()) {
        if (const MusicCue* c = find(zone))
            return c;
        const size_t dot = zone.rfind('.');
        zone = dot == std::string_view::npos ? std::string_view{} : zone.substr(0, dot);
    }
    return find("default");
}

MusicDirector::MusicDirector(MusicTable table, f32 fadeSeconds)
    : m_table(std::move(table)), m_fadeSeconds(std::max(fadeSeconds, 0.0f)) {
    m_voices.reserve(kMaxVoices + 1);
}

void MusicDirector::setZone(std::string_view zone) {
    if (m_hasZone && zone == m_zone)
        return;
    m_hasZone = true;
    m_zone.assign(zone);
    const MusicCue* next = m_table.resolve(zone);
    const i32 index = next ? static_cast<i32>(next - m_table.cues().data()) : -1;
    if (index == m_cue && next)
        return; // same cue: keep playing
    m_cue = index;

    // Fade every voice out except one already playing this file, which turns
    // back around (walking out of a zone and straight back in is seamless).
    bool found = false;
    for (MusicVoice& v : m_voices) {
        const bool same = next && !found && v.file == next->file;
        v.fadingIn = same;
        if (same) {
            v.cueGain = next->gain;
            found = true;
        }
    }
    if (next && !found) {
        if (m_voices.size() >= kMaxVoices) { // drop the quietest fading voice
            auto q = std::min_element(m_voices.begin(), m_voices.end(),
                                      [](const MusicVoice& a, const MusicVoice& b) { return a.level < b.level; });
            m_voices.erase(q);
        }
        MusicVoice v;
        v.id = m_nextId++;
        v.file = next->file;
        v.cueGain = next->gain;
        v.level = 0.0f;
        v.fadingIn = true;
        m_voices.push_back(std::move(v));
    }
}

void MusicDirector::update(f32 dt) {
    const f32 step = m_fadeSeconds > 0.0f ? dt / m_fadeSeconds : 1.0f;
    for (MusicVoice& v : m_voices) {
        v.level = std::clamp(v.level + (v.fadingIn ? step : -step), 0.0f, 1.0f);
        v.gain = v.cueGain * ease(v.level);
    }
    std::erase_if(m_voices, [](const MusicVoice& v) { return !v.fadingIn && v.level <= 0.0f; });
}

} // namespace dc::audio
