#include "dc/audio/sfx.hpp"

// TODO(H): sound effects (stub from the header PR; the sound effects thread fills it in).

namespace dc::audio {

SoundBank SoundBank::parse(std::string_view, u32* badLines) {
    if (badLines)
        *badLines = 0;
    return {};
}

void SoundBank::set(SoundCue cue) {
    m_cues.push_back(std::move(cue));
}

const SoundCue* SoundBank::find(std::string_view) const { return nullptr; }
const SoundCue* SoundBank::resolve(std::string_view) const { return nullptr; }

f32 sfxFalloff(f32, f32) { return 0.0f; }

SfxMixer::SfxMixer(SoundBank bank, u64 seed) : m_bank(std::move(bank)), m_rng(seed) {}
void SfxMixer::setListeners(std::span<const Listener> listeners) { m_listeners.assign(listeners.begin(), listeners.end()); }
u32 SfxMixer::play(const SoundRequest&) { return 0; }
void SfxMixer::update(f32) {}
void SfxMixer::finished(u32) {}

} // namespace dc::audio
