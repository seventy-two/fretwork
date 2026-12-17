// Tests for saving: a score written and read back is the same, and an
// edited note in a file from Guitar Pro 7 keeps what the model doesn't hold.
#include "edit.h"
#include "gp.h"
#include "gpwrite.h"
#include "tests.h"

using namespace fw;

namespace {

Score sample() {
    Score s;
    s.title = "Test \xE2\x80\x93 tune";
    s.artist = "Nobody";
    s.tempo = 100;
    s.masterBars.resize(3);
    s.masterBars[0].tempos.push_back({0, 100, {}});
    s.masterBars[0].repeatStart = true;
    s.masterBars[1].repeatCount = 2;
    s.masterBars[1].hasSection = true;
    s.masterBars[1].section = "Verse";
    s.masterBars[2].keySignature = 2;
    s.masterBars[2].numerator = 3;
    Track t;
    t.name = "Guitar";
    t.program = 29;
    t.staves.emplace_back();
    t.staves[0].tuning = {64, 59, 55, 50, 45, 40};
    t.staves[0].transpose = -12;
    s.tracks.push_back(t);
    Finish(s);
    auto& beats = s.tracks[0].staves[0].bars[0].voices[0].beats;
    beats.clear();
    for (int i = 0; i < 4; i++) {
        Beat b;
        b.duration = 4;
        Note n;
        n.string = i == 3 ? 4 : 6 - i;  // the last two on one string, for the hammer-on
        n.fret = 3 + i;
        if (i == 1) n.bend = {{0, 0}, {15, 4}, {60, 4}};
        if (i == 2) n.palmMute = n.vibrato = n.hammerPullOrigin = true;
        b.notes.push_back(n);
        beats.push_back(b);
    }
    auto& b2 = s.tracks[0].staves[0].bars[1].voices[0].beats;
    b2.clear();
    Beat whole;
    whole.duration = 1;
    Note n;
    n.string = 1;
    n.fret = 5;
    n.slideOut = Slide::Legato;
    whole.notes.push_back(n);
    b2.push_back(whole);
    Finish(s);
    return s;
}

}  // namespace

void RunWriterTests() {
    Score s = sample();
    auto bytes = WriteGp(s);
    CHECK(bytes.size() > 100);
    Score back;
    bool ok = true;
    try {
        back = LoadScore(bytes);
    } catch (const std::exception&) {
        ok = false;
    }
    CHECK(ok);
    if (!ok) return;
    CHECK_EQ(back.title, s.title);
    CHECK_EQ(back.artist, s.artist);
    CHECK_EQ(back.Bars(), 3);
    CHECK(back.masterBars[0].repeatStart);
    CHECK_EQ(back.masterBars[1].repeatCount, 2);
    CHECK_EQ(back.masterBars[1].section, std::string("Verse"));
    CHECK_EQ(back.masterBars[2].keySignature, 2);
    CHECK_EQ(back.masterBars[2].numerator, 3);
    CHECK_EQ(back.tracks[0].name, std::string("Guitar"));
    CHECK_EQ(back.tracks[0].Main().tuning.size(), size_t(6));
    const auto& beats = back.tracks[0].staves[0].bars[0].voices[0].beats;
    CHECK_EQ(beats.size(), size_t(4));
    if (beats.size() == 4) {
        CHECK_EQ(beats[0].notes[0].string, 6);
        CHECK_EQ(beats[0].notes[0].fret, 3);
        CHECK(beats[1].notes[0].HasBend());
        CHECK(beats[2].notes[0].palmMute);
        CHECK(beats[2].notes[0].vibrato);
        CHECK(beats[2].notes[0].hammerPullOrigin);
        CHECK(beats[3].notes[0].hammerPullDestination);
    }
    CHECK(back.tracks[0].staves[0].bars[1].voices[0].beats[0].notes[0].slideOut == Slide::Legato);

    // Edit the read-back score (now from a .gp, with its score.gpif) and
    // save again: the unedited beats are copied, the edited one rewritten.
    Caret c;
    c.beat = 0;
    c.string = 6;
    CHECK(MoveString(back, c, -1));  // top E fret 3 to the B string, fret 8
    std::string gpif = WriteGpif(back);
    CHECK(gpif.find("<GPIF") != std::string::npos);
    Score again = LoadScore(WriteGp(back, &bytes));
    const auto& b = again.tracks[0].staves[0].bars[0].voices[0].beats;
    CHECK_EQ(b[0].notes[0].string, 5);
    CHECK_EQ(b[0].notes[0].fret, 8);
    CHECK(b[1].notes[0].HasBend());
}
