// Background music: the zone table, the crossfading director, the engine on
// miniaudio's null device, and the zone the game picks.

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "dc/audio/audio.hpp"
#include "dc/audio/music.hpp"
#include "dc/core/file.hpp"
#include "music_zone.hpp"

using namespace dc;
using namespace dc::audio;

namespace {

MusicTable twoTracks() {
    return MusicTable::parse("default = calm.mp3 0.5\n"
                             "menu = calm.mp3 0.5\n"
                             "caves = drip.mp3\n");
}

const MusicVoice* voiceFor(const MusicDirector& d, std::string_view file) {
    for (const MusicVoice& v : d.voices())
        if (v.file == file)
            return &v;
    return nullptr;
}

} // namespace

TEST(MusicTable, ParsesZonesFilesAndGains) {
    u32 bad = 0;
    const MusicTable t = MusicTable::parse("# comment\n"
                                           "  default = quiet afternoon.mp3   # trailing comment\n"
                                           "menu=menu.mp3 0.25\r\n"
                                           "loud = loud.mp3 7\n"
                                           "no equals sign\n"
                                           " = nofile.mp3\n",
                                           &bad);
    EXPECT_EQ(bad, 2u);
    ASSERT_EQ(t.cues().size(), 3u);
    EXPECT_EQ(t.cues()[0].file, "quiet afternoon.mp3"); // spaces inside a name are kept
    EXPECT_FLOAT_EQ(t.cues()[0].gain, 1.0f);
    EXPECT_EQ(t.cues()[1].file, "menu.mp3");
    EXPECT_FLOAT_EQ(t.cues()[1].gain, 0.25f);
    EXPECT_FLOAT_EQ(t.cues()[2].gain, 1.0f); // clamped
}

TEST(MusicTable, ResolvesParentsThenDefault) {
    MusicTable t = MusicTable::parse("default = d.mp3\noverworld = o.mp3\noverworld.desert = s.mp3\n");
    EXPECT_EQ(t.resolve("overworld.desert.oasis")->file, "s.mp3");
    EXPECT_EQ(t.resolve("overworld.forest")->file, "o.mp3");
    EXPECT_EQ(t.resolve("hell")->file, "d.mp3");
    EXPECT_EQ(t.resolve("")->file, "d.mp3");
    t.set({"overworld", "o2.mp3", 1.0f});
    EXPECT_EQ(t.resolve("overworld")->file, "o2.mp3");
    EXPECT_EQ(MusicTable{}.resolve("menu"), nullptr);
}

TEST(MusicDirector, FadesInSoftly) {
    MusicDirector d(twoTracks(), 2.0f);
    d.setZone("menu");
    ASSERT_EQ(d.voices().size(), 1u);
    EXPECT_FLOAT_EQ(d.voices()[0].gain, 0.0f);
    d.update(1.0f);
    EXPECT_NEAR(d.voices()[0].gain, 0.25f, 1e-5f); // half way, eased: 0.5 * smoothstep(0.5)
    d.update(5.0f);
    EXPECT_FLOAT_EQ(d.voices()[0].gain, 0.5f);      // the cue's gain, never louder
}

TEST(MusicDirector, SameTrackAcrossZonesKeepsPlaying) {
    MusicDirector d(twoTracks(), 2.0f);
    d.setZone("menu");
    d.update(3.0f);
    const u32 id = d.voices()[0].id;
    d.setZone("overworld"); // no line of its own: default, the same file
    d.update(0.1f);
    ASSERT_EQ(d.voices().size(), 1u);
    EXPECT_EQ(d.voices()[0].id, id);
    EXPECT_FLOAT_EQ(d.voices()[0].gain, 0.5f);
}

TEST(MusicDirector, CrossfadesToANewTrack) {
    MusicDirector d(twoTracks(), 2.0f);
    d.setZone("menu");
    d.update(3.0f);
    d.setZone("caves");
    ASSERT_EQ(d.voices().size(), 2u);
    d.update(1.0f);
    const MusicVoice* calm = voiceFor(d, "calm.mp3");
    const MusicVoice* drip = voiceFor(d, "drip.mp3");
    ASSERT_TRUE(calm && drip);
    EXPECT_FALSE(calm->fadingIn);
    EXPECT_TRUE(drip->fadingIn);
    EXPECT_NEAR(calm->gain, 0.25f, 1e-5f);
    EXPECT_NEAR(drip->gain, 0.5f, 1e-5f);
    d.update(1.5f);
    ASSERT_EQ(d.voices().size(), 1u); // the old track is gone once silent
    EXPECT_EQ(d.voices()[0].file, "drip.mp3");
    EXPECT_EQ(d.cue()->zone, "caves");
}

TEST(MusicDirector, ComingBackTurnsTheFadeAround) {
    MusicDirector d(twoTracks(), 2.0f);
    d.setZone("menu");
    d.update(3.0f);
    const u32 id = d.voices()[0].id;
    d.setZone("caves");
    d.update(0.5f);
    d.setZone("menu");
    const MusicVoice* calm = voiceFor(d, "calm.mp3");
    ASSERT_TRUE(calm);
    EXPECT_EQ(calm->id, id); // not restarted from the top
    EXPECT_TRUE(calm->fadingIn);
    d.update(3.0f);
    ASSERT_EQ(d.voices().size(), 1u);
    EXPECT_EQ(d.voices()[0].id, id);
}

TEST(MusicDirector, ZoneWithoutMusicFadesToSilenceAndVoicesStayBounded) {
    MusicDirector d(MusicTable::parse("a = a.mp3\nb = b.mp3\nc = c.mp3\nd = d.mp3\n"), 1.0f);
    for (const char* z : {"a", "b", "c", "d", "a", "b"}) {
        d.setZone(z);
        d.update(0.1f);
        EXPECT_LE(d.voices().size(), MusicDirector::kMaxVoices);
    }
    d.setZone("nowhere"); // no default line either
    EXPECT_EQ(d.cue(), nullptr);
    d.update(2.0f);
    EXPECT_TRUE(d.voices().empty());
}

TEST(MusicDirector, CopiesStayValid) {
    MusicDirector a(twoTracks(), 1.0f);
    a.setZone("caves");
    const MusicDirector b = a;
    ASSERT_NE(b.cue(), nullptr);
    EXPECT_EQ(b.cue(), &b.table().cues()[2]);
}

TEST(AudioEngine, VolumesMultiply) {
    MusicVoice v;
    v.gain = 0.5f;
    EXPECT_FLOAT_EQ(musicAmplitude(v, {0.8f, 0.5f, 1.0f}), 0.2f);
    EXPECT_FLOAT_EQ(musicAmplitude(v, {0.0f, 1.0f, 1.0f}), 0.0f);
    EXPECT_FLOAT_EQ(musicAmplitude(v, {2.0f, 2.0f, 1.0f}), 0.5f); // clamped to 1
}

TEST(AudioEngine, SilentEngineStillDirectsMusic) {
    AudioDesc desc;
    desc.musicDir = DC_MUSIC_DIR;
    desc.silent = true;
    auto e = AudioEngine::create(desc);
    EXPECT_TRUE(e->isSilent());
    e->setMusicZone("menu");
    e->update(0.5f);
    ASSERT_NE(e->music().cue(), nullptr);
    EXPECT_EQ(e->music().cue()->file, "quiet_afternoon.mp3");
    EXPECT_EQ(e->music().voices().size(), 1u);
    EXPECT_EQ(e->playingSounds(), 0u);
}

TEST(AudioEngine, ShippedTableCoversTheGameZones) {
    const auto text = fs::readText(std::filesystem::path(DC_MUSIC_DIR) / "music.cfg");
    ASSERT_TRUE(text);
    u32 bad = 0;
    const MusicTable t = MusicTable::parse(*text, &bad);
    EXPECT_EQ(bad, 0u);
    for (bool inWorld : {false, true}) {
        const MusicCue* cue = t.resolve(game::musicZone({inWorld}));
        ASSERT_NE(cue, nullptr);
        EXPECT_TRUE(std::filesystem::is_regular_file(std::filesystem::path(DC_MUSIC_DIR) / cue->file)) << cue->file;
        EXPECT_GT(cue->gain, 0.0f);
        EXPECT_LE(cue->gain, 0.7f) << "music plays softly";
    }
}

TEST(AudioEngine, NullDeviceStreamsTheTrack) {
    AudioDesc desc;
    desc.musicDir = DC_MUSIC_DIR;
    desc.nullDevice = true;
    desc.fadeSeconds = 0.5f;
    auto e = AudioEngine::create(desc);
    if (e->isSilent())
        GTEST_SKIP() << "miniaudio could not start even without a device";
    e->setVolumes({1.0f, 1.0f, 1.0f});
    e->setMusicZone("menu");
    e->update(0.1f);
    EXPECT_EQ(e->playingSounds(), 1u);
    e->setMusicZone("overworld"); // same file: still one sound
    e->update(0.1f);
    EXPECT_EQ(e->playingSounds(), 1u);
}

TEST(AudioEngine, MissingFileIsReportedNotFatal) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_audio_test_missing";
    std::filesystem::create_directories(dir);
    ASSERT_TRUE(fs::writeTextAtomic(dir / "music.cfg", "default = not_here.mp3\n"));
    AudioDesc desc;
    desc.musicDir = dir;
    desc.nullDevice = true;
    auto e = AudioEngine::create(desc);
    e->setMusicZone("menu");
    for (int i = 0; i < 3; ++i)
        e->update(0.1f);
    EXPECT_EQ(e->playingSounds(), 0u);
    EXPECT_EQ(e->music().voices().size(), 1u); // the director carries on regardless
    std::filesystem::remove_all(dir);
}

TEST(MusicZone, MenusThenOverworld) {
    EXPECT_EQ(game::musicZone({false}), "menu");
    EXPECT_EQ(game::musicZone({true}), "overworld");
}
