// Tests for Rocksmith songs: the archive, the arrangement read into a
// score, and the recording's time-stretcher.
#include <cmath>
#include <cstring>
#include <memory>

#include "backing.h"
#include "gp.h"
#include "psarc.h"
#include "rocksmith.h"
#include "sequence.h"
#include "tests.h"

using namespace fw;

namespace {

void testAes() {
    // FIPS-197's AES-256 example.
    std::array<uint8_t, 32> key;
    for (int i = 0; i < 32; i++) key[size_t(i)] = uint8_t(i);
    uint8_t in[16], out[16];
    for (int i = 0; i < 16; i++) in[i] = uint8_t(i * 0x11);
    Aes256(key).EncryptBlock(in, out);
    static const uint8_t want[16] = {0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67, 0x45, 0xbf, 0xea, 0xfc, 0x49, 0x90, 0x4b, 0x49, 0x60, 0x89};
    CHECK(std::memcmp(out, want, 16) == 0);
    // CFB both ways, over a length that isn't whole blocks.
    std::vector<uint8_t> text(53);
    for (size_t i = 0; i < text.size(); i++) text[i] = uint8_t(i * 7 + 3);
    auto enc = CfbEncrypt(kPsarcKey, text);
    CHECK(enc != text);
    CHECK(CfbDecrypt(kPsarcKey, enc) == text);
}

void testPsarc() {
    std::vector<uint8_t> big(200000);
    for (size_t i = 0; i < big.size(); i++) big[i] = uint8_t((i * 2654435761u) >> 13);  // barely compressible
    std::vector<uint8_t> small(5000, 'a');
    auto data = MakePsarc({{"songs/arr/x_bass.xml", small}, {"audio/song.wem", big}}, 65536);
    Psarc p(data);
    CHECK_EQ(p.Names().size(), size_t(2));
    CHECK(p.Has("audio/song.wem"));
    CHECK(!p.Has("nope"));
    CHECK(p.Read("audio/song.wem") == big);
    CHECK(p.Read("songs/arr/x_bass.xml") == small);
    bool threw = false;
    try {
        Psarc bad(std::vector<uint8_t>(64, 0));
    } catch (const FormatError&) {
        threw = true;
    }
    CHECK(threw);
}

void testGridAndValues() {
    CHECK_EQ(RsGrid({0.0}), 1);
    CHECK_EQ(RsGrid({0.0, 0.5}), 2);
    CHECK_EQ(RsGrid({0.0, 0.25, 0.75}), 4);
    CHECK_EQ(RsGrid({0.0, 0.333, 0.667}), 3);
    CHECK_EQ(RsGrid({0.0, 0.51}), 2);  // a little late is still an eighth
    CHECK_EQ(RsGrid({0.0, 0.1667, 0.5}), 6);
    auto total = [](const std::vector<RsValue>& v) {
        int t = 0;
        for (const auto& x : v) t += x.Ticks();
        return t;
    };
    auto v = RsValues(0, 960);
    CHECK(v.size() == 1 && v[0].duration == 4 && v[0].dots == 0);
    v = RsValues(0, 1440);
    CHECK(v.size() == 1 && v[0].duration == 4 && v[0].dots == 1);
    v = RsValues(240, 720);  // off the beat: a sixteenth then an eighth
    CHECK_EQ(total(v), 720);
    CHECK(v.size() == 2 && v[0].duration == 16 && v[1].duration == 8);
    v = RsValues(0, 320);
    CHECK(v.size() == 1 && v[0].triplet && v[0].duration == 8);
    v = RsValues(320, 640);
    CHECK_EQ(total(v), 640);
    v = RsValues(0, 3840 + 960);
    CHECK_EQ(total(v), 4800);
}

// A bass part: four bars at 120 starting 1 s into the recording, a
// hammer-on, a slide into the next note and a palm-muted held note.
const char* kBassXml = R"(<?xml version="1.0"?>
<song>
  <title>Test Song</title><artistName>Someone</artistName><albumName>Album</albumName><albumYear>1981</albumYear>
  <arrangement>Bass</arrangement>
  <tuning string0="-2" string1="0" string2="0" string3="0" string4="0" string5="0"/>
  <capo>0</capo>
  <arrangementProperties pathBass="1"/>
  <ebeats count="17">
    <ebeat time="1.000" measure="1"/><ebeat time="1.500"/><ebeat time="2.000"/><ebeat time="2.500"/>
    <ebeat time="3.000" measure="2"/><ebeat time="3.500"/><ebeat time="4.000"/><ebeat time="4.500"/>
    <ebeat time="5.000" measure="3"/><ebeat time="5.500"/><ebeat time="6.000"/><ebeat time="6.500"/>
    <ebeat time="7.000" measure="4"/><ebeat time="7.500"/><ebeat time="8.000"/><ebeat time="8.500"/>
  </ebeats>
  <sections count="1"><section name="verse" number="1" startTime="3.000"/></sections>
  <transcriptionTrack difficulty="-1">
    <notes count="5">
      <note time="1.000" string="0" fret="3" sustain="0"/>
      <note time="1.250" string="0" fret="5" sustain="0" hammerOn="1"/>
      <note time="3.000" string="1" fret="2" sustain="0" linkNext="1" slideTo="4"/>
      <note time="3.500" string="1" fret="4" sustain="0"/>
      <note time="5.000" string="2" fret="0" sustain="1.0" palmMute="1"/>
    </notes>
    <chords count="0"/>
  </transcriptionTrack>
</song>)";

void testArrangement() {
    Score s = ReadRocksmithXml({kBassXml}, {"Bass"});
    CHECK_EQ(s.title, std::string("Test Song"));
    CHECK_EQ(s.artist, std::string("Someone"));
    // The first bar starts at 1 s: a bar of 2 s before it reaches back
    // past the recording's start.
    CHECK_EQ(s.Bars(), 5);
    CHECK(s.recording && std::fabs(s.recording->offset - (-1.0)) < 1e-9);
    CHECK_EQ(s.tracks.size(), size_t(1));
    const Track& t = s.tracks[0];
    CHECK_EQ(t.program, 33);
    CHECK_EQ(t.Main().tuning.size(), size_t(4));
    CHECK_EQ(t.Main().tuning.back(), 26);  // drop D: E lowered two
    CHECK(s.masterBars[2].hasSection && s.masterBars[2].section == "Verse");
    // The first played bar: the 3, hammered to a 5 an eighth later.
    const auto& beats = t.Main().bars[1].voices[0].beats;
    CHECK(beats.size() >= 2);
    if (beats.size() >= 2) {
        CHECK(beats[0].notes.size() == 1 && beats[0].notes[0].fret == 3 && beats[0].notes[0].string == 1);
        CHECK(beats[0].notes[0].hammerPullOrigin);
        CHECK_EQ(beats[0].duration, 8);
        CHECK(beats[1].notes.size() == 1 && beats[1].notes[0].fret == 5);
    }
    // The slide into the next note.
    const auto& b2 = t.Main().bars[2].voices[0].beats;
    CHECK(!b2.empty() && !b2[0].notes.empty() && b2[0].notes[0].slideOut == Slide::Legato);
    // The palm-muted note held for two beats (a half).
    const auto& b3 = t.Main().bars[3].voices[0].beats;
    CHECK(!b3.empty() && !b3[0].notes.empty() && b3[0].notes[0].palmMute && b3[0].duration == 2);
    // Every bar adds up.
    for (const auto& bar : t.Main().bars) {
        int ticks = 0;
        for (const auto& b : bar.voices[0].beats) ticks += b.ticks;
        CHECK_EQ(ticks, 4 * kTicksPerQuarter);
    }
    // Played back, the notes land when the arrangement has them.
    Sequence q = BuildSequence(s);
    std::vector<double> on;
    for (const auto& e : q.events)
        if (e.type == Event::On) on.push_back(e.time + s.recording->offset);
    // (The note slid into at 3.5 s isn't picked again.)
    const double want[] = {1.0, 1.25, 3.0, 5.0};
    CHECK_EQ(on.size(), size_t(4));
    for (size_t i = 0; i < std::min(on.size(), size_t(4)); i++) CHECK(std::fabs(on[i] - want[i]) < 1e-6);
}

void testFromArchive() {
    std::string xml = kBassXml;
    std::vector<uint8_t> wem(1000, 7), preview(100, 9);
    auto data = MakePsarc({{"songs/arr/test_bass.xml", {xml.begin(), xml.end()}},
                           {"songs/arr/test_vocals.xml", {'<', 'x', '/', '>'}},
                           {"audio/windows/1.wem", wem},
                           {"audio/windows/2.wem", preview}});
    Score s = LoadScore(data);
    CHECK_EQ(s.tracks.size(), size_t(1));  // no vocals
    CHECK(!s.tracks.empty() && s.tracks[0].name == "Bass");
    CHECK(s.recording && s.recording->wem == wem);  // the song, not its preview
}

void testBacking() {
    // A 440 Hz tone, 2 s at 48 kHz: at full speed it comes through as it
    // is; at half speed it keeps its pitch (the same zero crossings a
    // second) without dropping out.
    const int rate = 48000;
    auto pcm = std::make_shared<std::vector<int16_t>>(size_t(2 * 2 * rate));
    for (int i = 0; i < 2 * rate; i++) {
        int16_t v = int16_t(std::lround(10000 * std::sin(2 * 3.14159265358979 * 440 * i / rate)));
        (*pcm)[size_t(2 * i)] = (*pcm)[size_t(2 * i + 1)] = v;
    }
    Backing b;
    b.Set(pcm, rate);
    CHECK(std::fabs(b.Length() - 2.0) < 1e-9);
    std::vector<float> out(2 * 4800, 0.0f);
    b.Render(out.data(), 4800, 0.5, 1.0, 1.0f);
    CHECK(std::fabs(out[200] - (*pcm)[size_t(2 * (24000 + 100))] / 32768.0f) < 1e-4);
    // Before the start: silence.
    std::fill(out.begin(), out.end(), 0.0f);
    b.Render(out.data(), 64, -1.0, 1.0, 1.0f);
    CHECK(out[0] == 0 && out[127] == 0);
    // Half speed, in blocks as the player asks for it.
    const int n = rate;  // a second of output
    std::vector<float> slow(size_t(2 * n), 0.0f);
    double t = 0.2;
    for (int at = 0; at < n; at += 64) {
        b.Render(slow.data() + 2 * at, 64, t, 0.5, 1.0f);
        t += 64.0 / rate * 0.5;
    }
    int crossings = 0;
    float quietest = 1;
    for (int i = 2048; i + 1 < n; i++) {
        if ((slow[size_t(2 * i)] < 0) != (slow[size_t(2 * i + 2)] < 0)) crossings++;
    }
    for (int i = 2048; i + 480 < n; i += 480) {
        float peak = 0;
        for (int k = 0; k < 480; k++) peak = std::max(peak, std::fabs(slow[size_t(2 * (i + k))]));
        quietest = std::min(quietest, peak);
    }
    const double seconds = double(n - 2048) / rate;
    CHECK(std::fabs(crossings / seconds - 880) < 15);
    CHECK(quietest > 0.25f);  // no gaps where grains meet
}

}  // namespace

void RunRocksmithTests() {
    testAes();
    testPsarc();
    testGridAndValues();
    testArrangement();
    testFromArchive();
    testBacking();
}
