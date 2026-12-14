#include "dc/audio/sfx.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace dc::audio {
namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && isSpace(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back()))
        s.remove_suffix(1);
    return s;
}

// Next whitespace separated word of `s`, removed from it.
std::string_view nextWord(std::string_view& s) {
    s = trim(s);
    size_t end = 0;
    while (end < s.size() && !isSpace(s[end]))
        ++end;
    const std::string_view word = s.substr(0, end);
    s.remove_prefix(end);
    return word;
}

template <typename T>
bool parseNumber(std::string_view text, T& out) {
    const auto [p, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
    return ec == std::errc{} && p == text.data() + text.size();
}

// Applies one key=value to the cue; false for an unknown key or a bad number.
bool applyKey(SoundCue& cue, std::string_view key, std::string_view value) {
    if (key == "voices") {
        u32 n = 0;
        if (!parseNumber(value, n))
            return false;
        cue.maxVoices = std::clamp(n, 1u, SfxMixer::kMaxVoices);
        return true;
    }
    f32 x = 0.0f;
    if (!parseNumber(value, x) || !std::isfinite(x))
        return false;
    if (key == "gain")
        cue.gain = std::clamp(x, 0.0f, 1.0f);
    else if (key == "pitch")
        cue.pitchVariation = std::clamp(x, 0.0f, 0.5f);
    else if (key == "range")
        cue.range = std::clamp(x, 1.0f, 512.0f);
    else if (key == "gap")
        cue.minGap = std::clamp(x, 0.0f, 5.0f);
    else
        return false;
    return true;
}

// splitmix64: small, fast and good enough to pick files and pitches.
u64 nextRandom(u64& state) {
    u64 z = (state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

f32 uniform01(u64& state) { return static_cast<f32>(nextRandom(state) >> 40) / static_cast<f32>(1ull << 24); }

constexpr f32 kPanWidth = 0.8f;  // hard left/right sounds unnatural on headphones
constexpr f32 kPanFadeDist = 1.0f; // metres: a sound at the head is centred

} // namespace

SoundBank SoundBank::parse(std::string_view text, u32* badLines) {
    SoundBank bank;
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
        SoundCue cue;
        cue.name = std::string(trim(line.substr(0, eq)));
        std::string_view rest = line.substr(eq + 1);
        bool ok = !cue.name.empty();
        while (ok) {
            const std::string_view word = nextWord(rest);
            if (word.empty())
                break;
            if (const size_t keq = word.find('='); keq != std::string_view::npos)
                ok = applyKey(cue, word.substr(0, keq), word.substr(keq + 1));
            else
                cue.files.emplace_back(word);
        }
        if (!ok || cue.files.empty()) {
            ++bad;
            continue;
        }
        bank.set(std::move(cue));
    }
    if (badLines)
        *badLines = bad;
    return bank;
}

void SoundBank::set(SoundCue cue) {
    for (SoundCue& c : m_cues)
        if (c.name == cue.name) {
            c = std::move(cue);
            return;
        }
    m_cues.push_back(std::move(cue));
}

const SoundCue* SoundBank::find(std::string_view name) const {
    for (const SoundCue& c : m_cues)
        if (c.name == name)
            return &c;
    return nullptr;
}

const SoundCue* SoundBank::resolve(std::string_view name) const {
    while (!name.empty()) {
        if (const SoundCue* c = find(name))
            return c;
        const size_t dot = name.rfind('.');
        name = dot == std::string_view::npos ? std::string_view{} : name.substr(0, dot);
    }
    return nullptr;
}

f32 sfxFalloff(f32 distance, f32 range) {
    if (range <= 0.0f)
        return 1.0f;
    const f32 inner = range / 8.0f;
    if (distance <= inner)
        return 1.0f;
    if (distance >= range)
        return 0.0f;
    const f32 t = 1.0f - (distance - inner) / (range - inner);
    return t * t * (3.0f - 2.0f * t);
}

SfxMixer::SfxMixer(SoundBank bank, u64 seed) : m_bank(std::move(bank)), m_rng(seed) {
    m_cueStates.resize(m_bank.cues().size());
    m_voices.reserve(kMaxVoices + 1);
}

void SfxMixer::setListeners(std::span<const Listener> listeners) {
    m_listeners.assign(listeners.begin(), listeners.end());
}

u32 SfxMixer::play(const SoundRequest& request) {
    const SoundCue* cue = m_bank.resolve(request.name);
    if (!cue || cue->files.empty())
        return 0;
    const u32 cueIndex = static_cast<u32>(cue - m_bank.cues().data());
    CueState& state = m_cueStates[cueIndex];

    f32 gain = cue->gain * std::clamp(request.volume, 0.0f, 1.0f);
    f32 pan = 0.0f;
    if (request.position && !m_listeners.empty()) {
        const vec3 pos = *request.position;
        const Listener* nearest = &m_listeners[0];
        f32 best = glm::length(pos - nearest->position);
        for (const Listener& l : m_listeners) {
            const f32 d = glm::length(pos - l.position);
            if (d < best) {
                best = d;
                nearest = &l;
            }
        }
        gain *= sfxFalloff(best, cue->range);
        if (m_listeners.size() == 1) { // split screen shares the speakers: no pan
            const vec3 right = glm::cross(nearest->forward, kUp);
            const vec3 dir = pos - nearest->position;
            const vec2 flat{dir.x, dir.z};
            const f32 flatLen = glm::length(flat);
            const f32 rightLen = glm::length(right);
            if (flatLen > 1e-4f && rightLen > 1e-4f) {
                const f32 side = (flat.x * right.x + flat.y * right.z) / (flatLen * rightLen);
                pan = side * kPanWidth * std::min(flatLen / kPanFadeDist, 1.0f);
            }
        }
    }
    if (!(gain > 0.0f))
        return 0;
    if (state.sinceLast < cue->minGap)
        return 0;

    // Per-cue cap: the oldest voice of this cue makes room.
    const u32 cueCap = std::max(cue->maxVoices, 1u);
    u32 sameCue = 0;
    auto oldest = m_voices.end();
    for (auto it = m_voices.begin(); it != m_voices.end(); ++it)
        if (it->cue == cueIndex) {
            ++sameCue;
            if (oldest == m_voices.end() || it->age > oldest->age)
                oldest = it;
        }
    if (sameCue >= cueCap)
        m_voices.erase(oldest);

    // Global cap: the quietest voice makes room, unless the new one is quieter still.
    if (m_voices.size() >= kMaxVoices) {
        auto quietest = std::min_element(m_voices.begin(), m_voices.end(), [](const SfxVoice& a, const SfxVoice& b) {
            return a.gain < b.gain || (a.gain == b.gain && a.age > b.age);
        });
        if (gain < quietest->gain)
            return 0;
        m_voices.erase(quietest);
    }

    // A random file, never the one just played when there is a choice.
    const i32 count = static_cast<i32>(cue->files.size());
    i32 file = 0;
    if (count > 1) {
        const bool avoid = state.lastFile >= 0 && state.lastFile < count;
        const u64 choices = static_cast<u64>(avoid ? count - 1 : count);
        file = static_cast<i32>(nextRandom(m_rng) % choices);
        if (avoid && file >= state.lastFile)
            ++file;
    }
    state.lastFile = file;
    state.sinceLast = 0.0f;

    const f32 pv = cue->pitchVariation;
    const f32 variation = 1.0f + pv * (2.0f * uniform01(m_rng) - 1.0f);

    SfxVoice v;
    v.id = m_nextId++;
    if (m_nextId == 0)
        m_nextId = 1;
    v.file = cue->files[static_cast<size_t>(file)];
    v.gain = gain;
    v.pan = pan;
    v.pitch = std::max(request.pitch, 0.01f) * variation;
    v.age = 0.0f;
    v.cue = cueIndex;
    m_voices.push_back(std::move(v));
    return m_voices.back().id;
}

void SfxMixer::update(f32 dt) {
    dt = std::max(dt, 0.0f);
    for (SfxVoice& v : m_voices)
        v.age += dt;
    for (CueState& s : m_cueStates)
        s.sinceLast = std::min(s.sinceLast + dt, 1e9f);
    std::erase_if(m_voices, [](const SfxVoice& v) { return v.age > kMaxAge; });
}

void SfxMixer::finished(u32 voiceId) {
    std::erase_if(m_voices, [voiceId](const SfxVoice& v) { return v.id == voiceId; });
}

} // namespace dc::audio
