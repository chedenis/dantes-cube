#include "dc/audio/audio.hpp"

#include <algorithm>
#include <system_error>
#include <vector>

#include "dc/core/file.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"

#include <miniaudio.h>

namespace dc::audio {

f32 musicAmplitude(const MusicVoice& voice, const Volumes& v) {
    return voice.gain * std::clamp(v.music, 0.0f, 1.0f) * std::clamp(v.master, 0.0f, 1.0f);
}

f32 effectAmplitude(const SfxVoice& voice, const Volumes& v) {
    return voice.gain * std::clamp(v.effects, 0.0f, 1.0f) * std::clamp(v.master, 0.0f, 1.0f);
}

struct AudioEngine::Impl {
    struct Sound {
        u32 voiceId = 0;
        std::unique_ptr<ma_sound> sound; // miniaudio keeps pointers to it: fixed address
    };

    std::filesystem::path musicDir;
    MusicDirector director;
    SfxMixer effects; // TODO(H): load sounds.cfg and play the voices
    Volumes volumes;
    bool haveEngine = false;
    ma_engine engine{};
    std::vector<Sound> sounds;
    std::vector<std::string> missing; // files already reported, so the warning is once

    Impl(std::filesystem::path dir, MusicTable table, f32 fade)
        : musicDir(std::move(dir)), director(std::move(table), fade) {}

    ~Impl() {
        for (Sound& s : sounds)
            ma_sound_uninit(s.sound.get());
        sounds.clear();
        if (haveEngine)
            ma_engine_uninit(&engine);
    }

    bool open(bool nullDevice) {
        ma_engine_config cfg = ma_engine_config_init();
        if (nullDevice) { // mixes on demand, never touches a sound card
            cfg.noDevice = MA_TRUE;
            cfg.channels = 2;
            cfg.sampleRate = 48000;
        }
        haveEngine = ma_engine_init(&cfg, &engine) == MA_SUCCESS;
        return haveEngine;
    }

    Sound* soundFor(u32 id) {
        for (Sound& s : sounds)
            if (s.voiceId == id)
                return &s;
        return nullptr;
    }

    bool reported(const std::string& file) const {
        return std::find(missing.begin(), missing.end(), file) != missing.end();
    }

    void start(const MusicVoice& v) {
        if (reported(v.file))
            return;
        const std::filesystem::path path = musicDir / v.file;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) {
            DC_LOG_WARN("music: {} not found", path.string());
            missing.push_back(v.file);
            return;
        }
        Sound s;
        s.voiceId = v.id;
        s.sound = std::make_unique<ma_sound>();
        // Streamed (a few seconds decoded ahead, not the whole track in memory)
        // and opened on miniaudio's job thread so the frame never waits on disk.
        const ma_uint32 flags = MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_ASYNC | MA_SOUND_FLAG_NO_SPATIALIZATION;
#ifdef _WIN32
        const ma_result r = ma_sound_init_from_file_w(&engine, path.c_str(), flags, nullptr, nullptr, s.sound.get());
#else
        const ma_result r = ma_sound_init_from_file(&engine, path.c_str(), flags, nullptr, nullptr, s.sound.get());
#endif
        if (r != MA_SUCCESS) {
            DC_LOG_WARN("music: could not open {} ({})", path.string(), ma_result_description(r));
            missing.push_back(v.file);
            return;
        }
        ma_sound_set_looping(s.sound.get(), MA_TRUE);
        ma_sound_set_volume(s.sound.get(), 0.0f);
        ma_sound_start(s.sound.get());
        sounds.push_back(std::move(s));
    }

    // Makes the device sounds match the director's voices.
    void sync() {
        const std::span<const MusicVoice> voices = director.voices();
        std::erase_if(sounds, [&](Sound& s) {
            const bool alive = std::any_of(voices.begin(), voices.end(),
                                           [&](const MusicVoice& v) { return v.id == s.voiceId; });
            if (!alive)
                ma_sound_uninit(s.sound.get());
            return !alive;
        });
        for (const MusicVoice& v : voices) {
            Sound* s = soundFor(v.id);
            if (!s && v.fadingIn) {
                start(v);
                s = soundFor(v.id);
            }
            if (s)
                ma_sound_set_volume(s->sound.get(), musicAmplitude(v, volumes));
        }
    }
};

AudioEngine::AudioEngine(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}
AudioEngine::~AudioEngine() = default;

std::unique_ptr<AudioEngine> AudioEngine::create(const AudioDesc& desc) {
    MusicTable table;
    if (const auto text = fs::readText(desc.musicDir / "music.cfg")) {
        u32 bad = 0;
        table = MusicTable::parse(*text, &bad);
        if (bad)
            DC_LOG_WARN("music.cfg: skipped {} bad line(s)", bad);
    } else if (!desc.silent) {
        DC_LOG_WARN("music: no {} (no music)", (desc.musicDir / "music.cfg").string());
    }
    auto impl = std::make_unique<Impl>(desc.musicDir, std::move(table), desc.fadeSeconds);
    if (!desc.silent) {
        if (impl->open(desc.nullDevice))
            DC_LOG_INFO("audio: {} Hz, {} music zone(s)", ma_engine_get_sample_rate(&impl->engine),
                        impl->director.table().cues().size());
        else
            DC_LOG_WARN("audio: no sound device; playing silently");
    }
    return std::unique_ptr<AudioEngine>(new AudioEngine(std::move(impl)));
}

bool AudioEngine::isSilent() const { return !m_impl->haveEngine; }

void AudioEngine::setVolumes(const Volumes& v) { m_impl->volumes = v; }
const Volumes& AudioEngine::volumes() const { return m_impl->volumes; }

void AudioEngine::setMusicZone(std::string_view zone) { m_impl->director.setZone(zone); }

void AudioEngine::update(f32 dt) {
    DC_PROFILE_ZONE();
    m_impl->director.update(dt);
    if (m_impl->haveEngine)
        m_impl->sync();
}

void AudioEngine::setListeners(std::span<const Listener> listeners) { m_impl->effects.setListeners(listeners); }
u32 AudioEngine::playSound(const SoundRequest& request) { return m_impl->effects.play(request); }
const SfxMixer& AudioEngine::effects() const { return m_impl->effects; }

const MusicDirector& AudioEngine::music() const { return m_impl->director; }
u32 AudioEngine::playingSounds() const { return static_cast<u32>(m_impl->sounds.size()); }

} // namespace dc::audio
