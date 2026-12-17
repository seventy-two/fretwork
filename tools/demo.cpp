// demo writes demo.gp, a short made-up song for the README's screenshots
// and for trying things out: a guitar riff with techniques, bass and
// drums, a repeat with two endings, sections, a key, a change to 7/8 and
// a tempo change.
//
//   demo out.gp
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <utility>

#include "gpwrite.h"
#include "model.h"

using namespace fw;

namespace {

struct N {
    int string, fret;
};

Beat beat(int dur, std::initializer_list<N> notes, int dots = 0) {
    Beat b;
    b.duration = dur;
    b.dots = dots;
    for (const auto& n : notes) {
        Note x;
        x.string = n.string;
        x.fret = n.fret;
        b.notes.push_back(x);
    }
    return b;
}

Beat rest(int dur) { return beat(dur, {}); }

// Drums: string -1, fret is the General MIDI drum note.
Beat drums(int dur, std::initializer_list<int> keys) {
    Beat b;
    b.duration = dur;
    for (int k : keys) {
        Note x;
        x.string = -1;
        x.fret = k;
        b.notes.push_back(x);
    }
    return b;
}

constexpr int kKick = 36, kSnare = 38, kHat = 42, kCrash = 49, kRide = 51;

std::vector<Beat>& voice(Score& s, int track, int bar) { return s.tracks[size_t(track)].staves[0].bars[size_t(bar)].voices[0].beats; }

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: demo out.gp\n");
        return 2;
    }
    Score s;
    s.title = "Shredline Demo";
    s.artist = "Shredline";
    s.subtitle = "A made-up riff";
    s.tab = "Shredline";
    s.tempo = 112;
    const int bars = 12;
    s.masterBars.resize(bars);
    auto& m = s.masterBars;
    m[0].tempos.push_back({0, 112, "Steady"});
    m[0].hasSection = true, m[0].section = "Riff", m[0].sectionLetter = "A";
    m[0].keySignature = 1, m[0].minor = true;
    m[0].repeatStart = true;
    m[2].alternateEndings = 1;
    m[2].repeatCount = 2;
    m[3].alternateEndings = 2;
    m[4].hasSection = true, m[4].section = "Lead", m[4].sectionLetter = "B";
    m[4].doubleBar = false;
    m[7].doubleBar = true;
    m[8].hasSection = true, m[8].section = "Break", m[8].sectionLetter = "C";
    m[8].numerator = 7, m[8].denominator = 8;
    m[8].tempos.push_back({0, 132, {}});
    m[9].numerator = 7, m[9].denominator = 8;
    m[10].numerator = 4;
    m[11].fermata = true;
    for (int i = 1; i < bars; i++) m[size_t(i)].keySignature = 1, m[size_t(i)].minor = true;

    Track gtr;
    gtr.name = "Guitar";
    gtr.shortName = "gtr.";
    gtr.program = 29;  // overdriven guitar
    gtr.color = 0xA78BFA;
    gtr.staves.emplace_back();
    gtr.staves[0].tuning = {64, 59, 55, 50, 45, 40};
    gtr.staves[0].transpose = -12;
    Track bass;
    bass.name = "Bass";
    bass.shortName = "bass";
    bass.program = 33;
    bass.color = 0x60A5FA;
    bass.staves.emplace_back();
    bass.staves[0].tuning = {43, 38, 33, 28};
    bass.staves[0].transpose = -12;
    Track kit;
    kit.name = "Drums";
    kit.shortName = "drm.";
    kit.channel = 9;
    kit.color = 0xF472B6;
    kit.staves.emplace_back();
    kit.staves[0].percussion = true;
    kit.staves[0].tuning = {0, 0, 0, 0, 0, 0};
    kit.staves[0].showTab = false;
    s.tracks = {gtr, bass, kit};
    Finish(s);

    // --- guitar ---
    auto riff = [](bool second) {
        std::vector<Beat> v = {beat(8, {{6, 0}}), beat(8, {{6, 0}}), beat(8, {{6, 3}}), beat(8, {{6, 0}}),
                               beat(8, {{5, 2}}), beat(8, {{5, 2}}), beat(8, {{6, 3}}), beat(8, {{6, 5}})};
        for (int i = 0; i < 4; i++) v[size_t(i)].notes[0].palmMute = true;
        v[2].notes[0].hammerPullOrigin = true;
        v[2].notes[0].palmMute = false;
        v[6].notes[0].slideOut = Slide::Legato;
        if (second) v[7] = beat(8, {{5, 0}});
        return v;
    };
    voice(s, 0, 0) = riff(false);
    voice(s, 0, 1) = riff(true);
    {
        std::vector<Beat> v = {beat(8, {{6, 0}, {5, 2}}), beat(8, {{6, 0}, {5, 2}}), rest(8), beat(8, {{6, 3}, {5, 5}}),
                               beat(4, {{6, 5}, {5, 7}}, 1), beat(8, {{5, 2}})};
        voice(s, 0, 2) = v;
    }
    {
        std::vector<Beat> v = {beat(4, {{6, 0}, {5, 2}, {4, 2}}), beat(8, {{6, 0}, {5, 2}, {4, 2}}),
                               beat(8, {{6, 3}, {5, 5}, {4, 5}}), beat(2, {{6, 5}, {5, 7}, {4, 7}})};
        v[3].notes[0].letRing = v[3].notes[1].letRing = v[3].notes[2].letRing = true;
        voice(s, 0, 3) = v;
    }
    // A short lead line in E minor pentatonic.
    {
        std::vector<Beat> v = {beat(8, {{3, 7}}), beat(8, {{3, 9}}), beat(16, {{2, 8}}), beat(16, {{2, 10}}),
                               beat(8, {{2, 8}}), beat(4, {{3, 9}}), beat(4, {{3, 7}})};
        v[0].notes[0].hammerPullOrigin = true;
        v[3].notes[0].hammerPullOrigin = true;
        v[5].notes[0].bend = {{0, 0}, {15, 4}, {60, 4}};
        v[6].notes[0].vibrato = true;
        voice(s, 0, 4) = v;
    }
    {
        std::vector<Beat> v = {beat(8, {{1, 7}}), beat(8, {{1, 10}}), beat(8, {{2, 10}}), beat(8, {{2, 8}}),
                               beat(4, {{3, 9}}), beat(4, {{3, 9}})};
        v[1].notes[0].bend = {{0, 0}, {10, 2}, {30, 2}, {45, 0}, {60, 0}};
        v[4].notes[0].slideOut = Slide::Shift;
        v[5].notes[0].fret = 12;
        v[5].notes[0].vibrato = true;
        voice(s, 0, 5) = v;
    }
    {
        Beat a = beat(8, {{2, 8}}), b = beat(8, {{2, 10}}), c = beat(8, {{2, 8}});
        a.tupletNumerator = b.tupletNumerator = c.tupletNumerator = 3;
        a.tupletDenominator = b.tupletDenominator = c.tupletDenominator = 2;
        std::vector<Beat> v = {a, b, c, beat(4, {{3, 9}}), beat(2, {{3, 7}})};
        v[4].notes[0].vibrato = true;
        voice(s, 0, 6) = v;
    }
    {
        std::vector<Beat> v = {beat(1, {{4, 9}, {3, 9}, {2, 8}})};
        v[0].chord = "Em";
        voice(s, 0, 7) = v;
    }
    // 7/8: a 2+2+3 figure.
    for (int b : {8, 9}) {
        std::vector<Beat> v = {beat(8, {{6, 0}}), beat(8, {{6, 0}}), beat(8, {{6, 2}}), beat(8, {{6, 0}}),
                               beat(8, {{6, 3}}), beat(8, {{6, 2}}), beat(8, {{6, b == 8 ? 0 : 5}})};
        for (auto& x : v) x.notes[0].palmMute = true;
        if (b == 9) v[6].notes[0].palmMute = false, v[6].notes[0].accent = Accent::Normal;
        voice(s, 0, b) = v;
    }
    voice(s, 0, 10) = riff(false);
    {
        std::vector<Beat> v = {beat(1, {{6, 0}, {5, 2}, {4, 2}, {3, 0}})};
        for (auto& n : v[0].notes) n.letRing = true;
        v[0].notes[3].vibrato = true;
        voice(s, 0, 11) = v;
    }

    // --- bass ---
    for (int b = 0; b < bars; b++) {
        std::vector<Beat> v;
        if (b == 8 || b == 9) {
            v = {beat(4, {{4, 0}}), beat(4, {{4, 2}}), beat(4, {{4, 0}}, 1)};
        } else if (b == 11 || b == 7) {
            v = {beat(1, {{4, 0}})};
        } else if (b == 3) {
            v = {beat(4, {{4, 0}}), beat(8, {{4, 0}}), beat(8, {{4, 3}}), beat(2, {{4, 5}})};
        } else {
            v = {beat(8, {{4, 0}}), beat(8, {{4, 0}}), beat(8, {{4, 3}}), beat(8, {{4, 0}}),
                 beat(8, {{3, 2}}), beat(8, {{3, 2}}), beat(8, {{4, 3}}), beat(8, {{4, 5}})};
        }
        voice(s, 1, b) = v;
    }

    // --- drums ---
    for (int b = 0; b < bars; b++) {
        std::vector<Beat> v;
        if (b == 8 || b == 9) {
            v = {drums(8, {kKick, kHat}), drums(8, {kHat}), drums(8, {kSnare, kHat}), drums(8, {kHat}),
                 drums(8, {kKick, kHat}), drums(8, {kKick}), drums(8, {kSnare, kHat})};
        } else if (b == 7 || b == 11) {
            v = {drums(1, {kKick, kCrash})};
        } else {
            int top = b >= 4 && b < 8 ? kRide : kHat;
            for (int i = 0; i < 8; i++) {
                std::vector<int> k = {top};
                if (i == 0 || i == 5) k.push_back(kKick);
                if (i == 2 || i == 6) k.push_back(kSnare);
                Beat d;
                d.duration = 8;
                for (int key : k) {
                    Note x;
                    x.string = -1;
                    x.fret = key;
                    d.notes.push_back(x);
                }
                v.push_back(d);
            }
            if (b == 0 || b == 4 || b == 10) v[0].notes[0].fret = kCrash;
        }
        voice(s, 2, b) = v;
    }
    // Strings above are numbered as in Guitar Pro's editor (1 is the top
    // string); the model counts from the lowest.
    for (int t : {0, 1})
        for (auto& bar : s.tracks[size_t(t)].staves[0].bars)
            for (auto& v : bar.voices)
                for (auto& b : v.beats)
                    for (auto& n : b.notes) n.string = s.tracks[size_t(t)].staves[0].Strings() + 1 - n.string;
    Finish(s);

    auto bytes = WriteGp(s);
    std::ofstream out(argv[1], std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    return out ? 0 : 1;
}
