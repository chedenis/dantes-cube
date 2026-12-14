// Sound effects: the sound bank, distance falloff and the voice mixer
// (random files, pitch, gaps, caps, pan and split screen listeners).

#include <gtest/gtest.h>

#include <set>
#include <vector>

#include "dc/audio/sfx.hpp"

using namespace dc;
using namespace dc::audio;

namespace {

SoundBank bankOf(std::string_view text) {
    u32 bad = 0;
    SoundBank b = SoundBank::parse(text, &bad);
    EXPECT_EQ(bad, 0u);
    return b;
}

// A listener at the origin looking down -Z: +X is to the right.
Listener origin() { return {}; }

SoundRequest at(std::string_view name, vec3 pos) {
    SoundRequest r;
    r.name = name;
    r.position = pos;
    return r;
}

SoundRequest flat(std::string_view name) {
    SoundRequest r;
    r.name = name;
    return r;
}

const SfxVoice* voice(const SfxMixer& m, u32 id) {
    for (const SfxVoice& v : m.voices())
        if (v.id == id)
            return &v;
    return nullptr;
}

} // namespace

TEST(SoundBank, ParsesFilesKeysAndComments) {
    u32 bad = 0;
    const SoundBank b = SoundBank::parse("# a comment\n"
                                         "block.break = a.wav b.wav   # trailing\n"
                                         "  ui.click=click.wav gain=0.5 pitch=0.2 range=40 voices=2 gap=0.1\r\n"
                                         "loud = l.wav gain=7 voices=0\n"
                                         "\n"
                                         "no equals sign\n"
                                         "empty =\n"
                                         " = nameless.wav\n"
                                         "badnum = x.wav gain=loud\n"
                                         "badkey = x.wav colour=red\n"
                                         "onlykeys = gain=0.5\n",
                                         &bad);
    EXPECT_EQ(bad, 6u);
    ASSERT_EQ(b.cues().size(), 3u);
    const SoundCue& brk = b.cues()[0];
    EXPECT_EQ(brk.name, "block.break");
    ASSERT_EQ(brk.files.size(), 2u);
    EXPECT_EQ(brk.files[1], "b.wav");
    EXPECT_FLOAT_EQ(brk.gain, 1.0f); // defaults
    EXPECT_EQ(brk.maxVoices, 4u);
    const SoundCue& click = b.cues()[1];
    EXPECT_EQ(click.files, std::vector<std::string>{"click.wav"});
    EXPECT_FLOAT_EQ(click.gain, 0.5f);
    EXPECT_FLOAT_EQ(click.pitchVariation, 0.2f);
    EXPECT_FLOAT_EQ(click.range, 40.0f);
    EXPECT_EQ(click.maxVoices, 2u);
    EXPECT_FLOAT_EQ(click.minGap, 0.1f);
    EXPECT_FLOAT_EQ(b.cues()[2].gain, 1.0f); // clamped
    EXPECT_EQ(b.cues()[2].maxVoices, 1u);    // at least one
}

TEST(SoundBank, FallsBackToParentsWithoutDefault) {
    SoundBank b = bankOf("block.break = dirt.wav\nblock.break.stone = stone.wav\nstep = step.wav\n");
    EXPECT_EQ(b.resolve("block.break.stone")->files[0], "stone.wav");
    EXPECT_EQ(b.resolve("block.break.stone.mossy")->files[0], "stone.wav");
    EXPECT_EQ(b.resolve("block.break.glass")->files[0], "dirt.wav");
    EXPECT_EQ(b.resolve("step.gravel")->files[0], "step.wav");
    EXPECT_EQ(b.resolve("block"), nullptr);
    EXPECT_EQ(b.resolve("creature.hurt.rabbit"), nullptr);
    EXPECT_EQ(b.resolve(""), nullptr);
    SoundCue c;
    c.name = "step";
    c.files = {"step2.wav"};
    b.set(c);
    EXPECT_EQ(b.cues().size(), 3u); // replaced, not added
    EXPECT_EQ(b.resolve("step.grass")->files[0], "step2.wav");
}

TEST(SfxFalloff, FullNearSmoothToSilentAtRange) {
    EXPECT_FLOAT_EQ(sfxFalloff(0.0f, 24.0f), 1.0f);
    EXPECT_FLOAT_EQ(sfxFalloff(3.0f, 24.0f), 1.0f); // range / 8
    EXPECT_FLOAT_EQ(sfxFalloff(24.0f, 24.0f), 0.0f);
    EXPECT_FLOAT_EQ(sfxFalloff(100.0f, 24.0f), 0.0f);
    EXPECT_NEAR(sfxFalloff(13.5f, 24.0f), 0.5f, 1e-5f); // half way, smoothstep(0.5)
    f32 last = 1.0f;
    for (f32 d = 3.0f; d <= 24.0f; d += 0.5f) {
        const f32 f = sfxFalloff(d, 24.0f);
        EXPECT_LE(f, last);
        last = f;
    }
    EXPECT_FLOAT_EQ(sfxFalloff(1000.0f, 0.0f), 1.0f);
}

TEST(SfxMixer, UnknownNameAndOutOfRangePlayNothing) {
    SfxMixer m(bankOf("step = s.wav range=16\n"));
    const Listener l = origin();
    m.setListeners({&l, 1});
    EXPECT_EQ(m.play(flat("ui.click")), 0u);
    EXPECT_EQ(m.play(at("step.grass", {0.0f, 0.0f, -20.0f})), 0u);
    SoundRequest quiet = flat("step");
    quiet.volume = 0.0f;
    EXPECT_EQ(m.play(quiet), 0u);
    EXPECT_TRUE(m.voices().empty());
    EXPECT_NE(m.play(at("step.grass", {0.0f, 0.0f, -10.0f})), 0u);
}

TEST(SfxMixer, NonPositionalIsFullAndCentred) {
    SfxMixer m(bankOf("ui.click = c.wav gain=0.5\n"));
    const Listener l = origin();
    m.setListeners({&l, 1});
    SoundRequest r = flat("ui.click");
    r.volume = 0.5f;
    const SfxVoice* v = voice(m, m.play(r));
    ASSERT_TRUE(v);
    EXPECT_FLOAT_EQ(v->gain, 0.25f);
    EXPECT_FLOAT_EQ(v->pan, 0.0f);
    EXPECT_EQ(v->file, "c.wav");
}

TEST(SfxMixer, NoListenersHearsEverythingFull) {
    SfxMixer m(bankOf("step = s.wav\n"));
    const SfxVoice* v = voice(m, m.play(at("step", {500.0f, 0.0f, 0.0f})));
    ASSERT_TRUE(v);
    EXPECT_FLOAT_EQ(v->gain, 1.0f);
    EXPECT_FLOAT_EQ(v->pan, 0.0f);
}

TEST(SfxMixer, RandomFileNeverRepeats) {
    SfxMixer m(bankOf("hit = a.wav b.wav c.wav gap=0\n"));
    std::string last;
    std::set<std::string> seen;
    for (int i = 0; i < 200; ++i) {
        const u32 id = m.play(flat("hit"));
        ASSERT_NE(id, 0u);
        const std::string file = voice(m, id)->file;
        EXPECT_NE(file, last);
        seen.insert(file);
        last = file;
        m.finished(id);
    }
    EXPECT_EQ(seen.size(), 3u);
}

TEST(SfxMixer, PitchVariesWithinRange) {
    SfxMixer m(bankOf("hit = a.wav pitch=0.1 gap=0 voices=32\n"));
    f32 lo = 10.0f;
    f32 hi = 0.0f;
    for (int i = 0; i < 300; ++i) {
        SoundRequest r = flat("hit");
        r.pitch = 2.0f;
        const u32 id = m.play(r);
        const f32 p = voice(m, id)->pitch;
        EXPECT_GE(p, 2.0f * 0.9f - 1e-5f);
        EXPECT_LE(p, 2.0f * 1.1f + 1e-5f);
        lo = std::min(lo, p);
        hi = std::max(hi, p);
        m.finished(id);
    }
    EXPECT_LT(lo, 1.9f); // actually spread, not constant
    EXPECT_GT(hi, 2.1f);
}

TEST(SfxMixer, MinimumGapDropsRepeats) {
    SfxMixer m(bankOf("step = s.wav gap=0.1\nother = o.wav gap=0.1\n"));
    EXPECT_NE(m.play(flat("step")), 0u);
    EXPECT_EQ(m.play(flat("step.grass")), 0u); // same cue
    EXPECT_NE(m.play(flat("other")), 0u);      // gaps are per cue
    m.update(0.05f);
    EXPECT_EQ(m.play(flat("step")), 0u);
    m.update(0.06f);
    EXPECT_NE(m.play(flat("step")), 0u);
}

TEST(SfxMixer, PerCueCapStopsTheOldest) {
    SfxMixer m(bankOf("step = s.wav voices=2 gap=0\nui = u.wav\n"));
    const u32 a = m.play(flat("step"));
    m.update(0.1f);
    const u32 ui = m.play(flat("ui"));
    const u32 b = m.play(flat("step"));
    m.update(0.1f);
    const u32 c = m.play(flat("step"));
    ASSERT_TRUE(a && b && c && ui);
    EXPECT_EQ(voice(m, a), nullptr);
    EXPECT_NE(voice(m, b), nullptr);
    EXPECT_NE(voice(m, c), nullptr);
    EXPECT_NE(voice(m, ui), nullptr); // other cues untouched
    EXPECT_EQ(m.voices().size(), 3u);
}

TEST(SfxMixer, GlobalCapDropsTheQuietest) {
    // Two cues of 16 fill the mixer without hitting a per-cue cap.
    SfxMixer m(bankOf("x = x.wav gap=0 voices=16\ny = y.wav gap=0 voices=16\nz = z.wav gap=0\n"));
    u32 quietId = 0;
    for (u32 i = 0; i < SfxMixer::kMaxVoices; ++i) {
        SoundRequest r = flat(i % 2 ? "x" : "y");
        r.volume = i == 5 ? 0.1f : 0.5f;
        const u32 id = m.play(r);
        ASSERT_NE(id, 0u);
        if (i == 5)
            quietId = id;
    }
    EXPECT_EQ(m.voices().size(), SfxMixer::kMaxVoices);
    SoundRequest quieter = flat("z");
    quieter.volume = 0.05f;
    EXPECT_EQ(m.play(quieter), 0u); // quieter than everything: refused
    const u32 loud = m.play(flat("z"));
    EXPECT_NE(loud, 0u);
    EXPECT_EQ(m.voices().size(), SfxMixer::kMaxVoices);
    EXPECT_EQ(voice(m, quietId), nullptr);
    EXPECT_NE(voice(m, loud), nullptr);
}

TEST(SfxMixer, PansWithOneListener) {
    SfxMixer m(bankOf("step = s.wav gap=0 voices=8\n"));
    const Listener l = origin();
    m.setListeners({&l, 1});
    const f32 right = voice(m, m.play(at("step", {5.0f, 0.0f, 0.0f})))->pan;
    const f32 left = voice(m, m.play(at("step", {-5.0f, 0.0f, 0.0f})))->pan;
    const f32 ahead = voice(m, m.play(at("step", {0.0f, 2.0f, -5.0f})))->pan;
    const f32 close = voice(m, m.play(at("step", {0.2f, 0.0f, 0.0f})))->pan;
    EXPECT_NEAR(right, 0.8f, 1e-5f);
    EXPECT_NEAR(left, -0.8f, 1e-5f);
    EXPECT_NEAR(ahead, 0.0f, 1e-5f);
    EXPECT_GT(close, 0.0f);
    EXPECT_LT(close, 0.3f); // a sound at the head is near the centre

    // Turned around (looking down +Z) the sides swap.
    Listener back;
    back.forward = {0.0f, 0.0f, 1.0f};
    m.setListeners({&back, 1});
    EXPECT_LT(voice(m, m.play(at("step", {5.0f, 0.0f, 0.0f})))->pan, 0.0f);
}

TEST(SfxMixer, SplitScreenNoPanNearestListener) {
    SfxMixer m(bankOf("step = s.wav range=24 gap=0 voices=8\n"));
    Listener ls[2];
    ls[0].position = {0.0f, 0.0f, 0.0f};
    ls[1].position = {100.0f, 0.0f, 0.0f};
    m.setListeners(ls);
    const SfxVoice* nearSecond = voice(m, m.play(at("step", {101.0f, 0.0f, 0.0f})));
    ASSERT_TRUE(nearSecond);
    EXPECT_FLOAT_EQ(nearSecond->gain, 1.0f);
    EXPECT_FLOAT_EQ(nearSecond->pan, 0.0f);
    const SfxVoice* between = voice(m, m.play(at("step", {13.5f, 0.0f, 0.0f})));
    ASSERT_TRUE(between);
    EXPECT_NEAR(between->gain, 0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(between->pan, 0.0f);
    EXPECT_EQ(m.play(at("step", {50.0f, 0.0f, 0.0f})), 0u); // out of range of both
}

TEST(SfxMixer, VoicesAgeOutAndFinish) {
    SfxMixer m(bankOf("a = a.wav\nb = b.wav\n"));
    const u32 a = m.play(flat("a"));
    const u32 b = m.play(flat("b"));
    EXPECT_NE(a, b);
    m.finished(a);
    EXPECT_EQ(voice(m, a), nullptr);
    m.update(SfxMixer::kMaxAge * 0.5f);
    EXPECT_NE(voice(m, b), nullptr);
    m.update(SfxMixer::kMaxAge);
    EXPECT_TRUE(m.voices().empty());
}

TEST(SfxMixer, SameSeedSameChoices) {
    const SoundBank bank = bankOf("hit = a.wav b.wav c.wav d.wav gap=0\n");
    SfxMixer x(bank, 42);
    SfxMixer y(bank, 42);
    for (int i = 0; i < 20; ++i) {
        const u32 a = x.play(flat("hit"));
        const u32 b = y.play(flat("hit"));
        EXPECT_EQ(voice(x, a)->file, voice(y, b)->file);
        EXPECT_FLOAT_EQ(voice(x, a)->pitch, voice(y, b)->pitch);
        x.finished(a);
        y.finished(b);
    }
}
