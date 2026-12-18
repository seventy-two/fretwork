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
#include "sing.h"
#include "sng.h"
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

void testVocals() {
    // The vocals become a sung track, last: a syllable on each note, "-"
    // kept to join a word, "+" ending a line.
    std::string xml = kBassXml;
    std::string vocals = R"(<?xml version="1.0"?>
<vocals count="4">
  <vocal time="3.000" note="64" length="0.400" lyric="Hel-"/>
  <vocal time="3.500" note="62" length="0.400" lyric="lo+"/>
  <vocal time="5.000" note="60" length="0.900" lyric="world"/>
  <vocal time="6.000" note="254" length="0.400" lyric="again+"/>
</vocals>)";
    auto data = MakePsarc({{"songs/arr/test_bass.xml", {xml.begin(), xml.end()}},
                           {"songs/arr/test_vocals.xml", {vocals.begin(), vocals.end()}},
                           {"songs/arr/test_jvocals.xml", {vocals.begin(), vocals.end()}}});
    Score s = LoadScore(data);
    CHECK_EQ(s.tracks.size(), size_t(2));  // the Japanese vocals left out
    if (s.tracks.size() != 2) return;
    const Track& v = s.tracks[1];
    CHECK_EQ(v.name, std::string("Vocals"));
    CHECK(IsVocal(v) && HasLyrics(v));
    CHECK(!v.Main().showTab);
    std::vector<std::string> lyrics;
    std::vector<int> pitches;
    std::vector<bool> lines;
    for (const auto& bar : v.Main().bars)
        for (const auto& bt : bar.voices[0].beats)
            if (!bt.notes.empty() && !bt.notes[0].tieDestination) {
                lyrics.push_back(bt.lyric);
                pitches.push_back(PitchOf(v.Main(), bt.notes[0]));
                lines.push_back(bt.lyricLine);
            }
    CHECK(lyrics == std::vector<std::string>({"Hel-", "lo", "world", "again"}));
    CHECK(pitches == std::vector<int>({64, 62, 60, 60}));  // no pitch given: middle C
    CHECK(lines == std::vector<bool>({true, false, true, false}));
    // Sung, it's two lines: "Hello", "world again".
    SingChart c = BuildSingChart(s, BuildSequence(s), 1);
    CHECK_EQ(c.lines.size(), size_t(2));
    CHECK(c.syllables.size() == 4 && c.syllables[0].joined && c.syllables[0].text == "Hel");

    // The same from a .sng.
    Sng sng;
    sng.vocals = {{3.0f, 0.4f, 64, "Hel-"}, {3.5f, 0.4f, 62, "lo+"}};
    Sng back;
    try {
        back = ReadSng(MakeSng(sng));
    } catch (const FormatError&) {
    }
    CHECK(back.vocals.size() == 2 && back.vocals[1].lyric == "lo+" && back.vocals[1].note == 62 && back.vocals[0].time == 3.0f);
}

void testCtr() {
    // NIST SP 800-38A's CTR-AES256 example, its first two blocks.
    std::array<uint8_t, 32> key;
    const char* hex = "603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4";
    for (size_t i = 0; i < 32; i++) key[i] = uint8_t(std::stoi(std::string(hex + 2 * i, 2), nullptr, 16));
    uint8_t iv[16];
    for (int i = 0; i < 16; i++) iv[i] = uint8_t(0xf0 + i);
    const uint8_t plain[32] = {0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
                               0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03, 0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51};
    const uint8_t want[32] = {0x60, 0x1e, 0xc3, 0x13, 0x77, 0x57, 0x89, 0xa5, 0xb7, 0xa7, 0xf5, 0x04, 0xbb, 0xf3, 0xd2, 0x28,
                              0xf4, 0x43, 0xe3, 0xca, 0x4d, 0x62, 0xb5, 0x9a, 0xca, 0x84, 0xe9, 0x90, 0xca, 0xca, 0xf5, 0xc5};
    auto enc = CtrCrypt(key, iv, plain, 32);
    CHECK(std::memcmp(enc.data(), want, 32) == 0);
    // Not whole blocks, back again.
    CHECK(CtrCrypt(key, iv, enc.data(), 20) == std::vector<uint8_t>(plain, plain + 20));
}

// kBassXml as the game's .sng has it, its notes at the hardest of two
// levels (the easier one has a stray note the score mustn't get).
Sng bassSng() {
    using namespace sngmask;
    Sng s;
    for (int i = 0; i < 16; i++) s.beats.push_back({float(1.0 + 0.5 * i), i / 4 + 1, i % 4, i % 4 == 0 ? 1u : 0u});
    s.phrases = {{1, "p1"}};
    s.iterations = {{0, 1.0f, 9.0f}};
    s.sections = {{"verse", 3.0f, 9.0f}};
    s.tuning = {-2, 0, 0, 0, 0, 0};
    SngLevel easy, hard;
    easy.difficulty = 0;
    SngNote stray;
    stray.time = 1.0f;
    stray.fret = 9;
    easy.notes = {stray};
    hard.difficulty = 1;
    auto note = [](float t, int string, int fret, uint32_t mask) {
        SngNote n;
        n.time = t;
        n.string = string;
        n.fret = fret;
        n.mask = mask | kSingle;
        return n;
    };
    hard.notes = {note(1.0f, 0, 3, 0), note(1.25f, 0, 5, kHammerOn), note(3.0f, 1, 2, kSlide | kParent), note(3.5f, 1, 4, kChild),
                  note(5.0f, 2, 0, kPalmMute | kSustain)};
    hard.notes[2].slideTo = 4;
    hard.notes[4].sustain = 1.0f;
    s.levels = {easy, hard};
    return s;
}

void testSng() {
    // Written and read back.
    Sng in = bassSng();
    in.chords = {{0, {3, 5, 5, -1, -1, -1}, {1, 3, 4, -1, -1, -1}, "C5"}};
    in.chordNotes.resize(1);
    in.chordNotes[0].bends[1] = {{2.0f, 1.0f}, {2.5f, 2.0f}};
    in.capo = 2;
    auto file = MakeSng(in);
    Sng out = ReadSng(file);
    CHECK_EQ(out.beats.size(), size_t(16));
    CHECK(out.beats.size() == 16 && out.beats[4].beat == 0 && out.beats[5].beat == 1 && out.beats[15].time == 8.5f);
    CHECK_EQ(out.levels.size(), size_t(2));
    CHECK(out.levels.size() == 2 && out.levels[1].notes.size() == 5 && out.levels[1].notes[2].slideTo == 4);
    CHECK(out.chords.size() == 1 && out.chords[0].frets[2] == 5 && out.chords[0].frets[3] == -1 && out.chords[0].name == "C5");
    CHECK(out.chordNotes.size() == 1 && out.chordNotes[0].bends[1].size() == 2 && out.chordNotes[0].bends[1][1].step == 2.0f);
    CHECK_EQ(out.capo, 2);
    CHECK(out.tuning == in.tuning);
    CHECK(out.sections.size() == 1 && out.sections[0].name == "verse");
    // Cut short, or not one at all: an error, not a crash.
    for (size_t n : {size_t(4), size_t(30), file.size() / 2}) {
        bool threw = false;
        try {
            ReadSng(std::vector<uint8_t>(file.begin(), file.begin() + long(n)));
        } catch (const FormatError&) {
            threw = true;
        }
        CHECK(threw);
    }
}

// An archive with only .sng files (as DLC Builder makes them) reads as the
// same score as the XML, named and titled by its manifests.
void testSngArchive() {
    using namespace sngmask;
    Sng bass = bassSng();
    // A lead part: a C5 shape, then the same shape with its notes'
    // own techniques (the middle one bent).
    Sng lead = bassSng();
    lead.tuning = {0, 0, 0, 0, 0, 0};
    lead.chords = {{0, {3, 5, 5, -1, -1, -1}, {1, 3, 4, -1, -1, -1}, "C5"}};
    lead.chordNotes.resize(1);
    lead.chordNotes[0].mask[1] = kBend;
    lead.chordNotes[0].bends[1] = {{3.0f, 2.0f}};
    SngNote c1, c2;
    c1.time = 1.0f;
    c1.chord = 0;
    c1.mask = kChord | kPalmMute;
    c1.string = c1.fret = -1;
    c2 = c1;
    c2.time = 3.0f;
    c2.mask = kChord | kChordNotes;
    c2.chordNotes = 0;
    c2.sustain = 1.0f;
    lead.levels[1].notes = {c1, c2};
    std::string manifest = R"({"Entries": {"X": {"Attributes": {"AlbumName": "Album", "ArrangementName": "Bass",
        "ArrangementProperties": {"pathBass": 1}, "ArtistName": "Someone", "SongName": "Caf\u00e9 \"Song\"", "SongYear": 1981}}}})";
    std::string leadManifest = R"({"Entries": {"X": {"Attributes": {"ArrangementName": "Lead", "ArrangementProperties": {"pathBass": 0}}}}})";
    std::vector<uint8_t> wem(1000, 7);
    auto data = MakePsarc({{"songs/bin/generic/test_bass.sng", MakeSng(bass)},
                           {"songs/bin/generic/test_lead.sng", MakeSng(lead)},
                           {"songs/bin/generic/test_vocals.sng", {1, 2, 3}},
                           {"manifests/songs_dlc_test/test_bass.json", {manifest.begin(), manifest.end()}},
                           {"manifests/songs_dlc_test/test_lead.json", {leadManifest.begin(), leadManifest.end()}},
                           {"audio/windows/1.wem", wem}});
    Score s = LoadScore(data);
    CHECK_EQ(s.title, std::string("Caf\xC3\xA9 \"Song\""));
    CHECK_EQ(s.artist, std::string("Someone"));
    CHECK_EQ(s.album, std::string("Album (1981)"));
    CHECK(s.recording && s.recording->wem == wem);
    CHECK_EQ(s.tracks.size(), size_t(2));  // lead first, no vocals
    if (s.tracks.size() != 2) return;
    CHECK_EQ(s.tracks[0].name, std::string("Lead"));
    CHECK_EQ(s.tracks[1].name, std::string("Bass"));
    CHECK_EQ(s.tracks[1].program, 33);

    // The bass, beat for beat as from the XML.
    Score x = ReadRocksmithXml({kBassXml}, {"Bass"});
    CHECK_EQ(s.Bars(), x.Bars());
    CHECK(s.masterBars.size() > 2 && s.masterBars[2].hasSection && s.masterBars[2].section == "Verse");
    const Staff &a = s.tracks[1].Main(), &b = x.tracks[0].Main();
    CHECK(a.tuning == b.tuning);
    for (size_t bar = 0; bar < a.bars.size() && bar < b.bars.size(); bar++) {
        const auto& gotBeats = a.bars[bar].voices[0].beats;
        const auto& wantBeats = b.bars[bar].voices[0].beats;
        CHECK_EQ(gotBeats.size(), wantBeats.size());
        for (size_t i = 0; i < gotBeats.size() && i < wantBeats.size(); i++) {
            CHECK_EQ(gotBeats[i].duration, wantBeats[i].duration);
            CHECK_EQ(gotBeats[i].notes.size(), wantBeats[i].notes.size());
            for (size_t k = 0; k < gotBeats[i].notes.size() && k < wantBeats[i].notes.size(); k++) {
                const Note &na = gotBeats[i].notes[k], &nb = wantBeats[i].notes[k];
                CHECK(na.string == nb.string && na.fret == nb.fret && na.hammerPullOrigin == nb.hammerPullOrigin && na.slideOut == nb.slideOut &&
                      na.palmMute == nb.palmMute && na.tieDestination == nb.tieDestination);
            }
        }
    }

    // The lead's chords: the shape's three notes, palm-muted from the
    // chord, then with the bend on its middle string.
    const Staff& l = s.tracks[0].Main();
    const auto& first = l.bars[1].voices[0].beats;
    CHECK(!first.empty() && first[0].notes.size() == 3 && first[0].notes[0].palmMute);
    const auto& second = l.bars[2].voices[0].beats;
    CHECK(!second.empty() && second[0].notes.size() == 3);
    if (!second.empty() && second[0].notes.size() == 3) {
        int bent = 0;
        for (const auto& n : second[0].notes) {
            CHECK(!n.palmMute);
            if (n.bend.empty()) continue;
            bent++;
            CHECK_EQ(n.fret, 5);
        }
        CHECK_EQ(bent, 1);
    }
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
    testCtr();
    testSng();
    testSngArchive();
    testVocals();
    testBacking();
}
