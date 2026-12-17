// Tests for the editing operations and undo.
#include "edit.h"
#include "tests.h"

using namespace fw;

namespace {

// A guitar in standard tuning, one 4/4 bar of four quarter notes on the
// G string (3), frets 0–3.
Score guitar() {
    Score s;
    s.masterBars.resize(2);
    Track t;
    t.staves.emplace_back();
    t.staves[0].tuning = {64, 59, 55, 50, 45, 40};
    s.tracks.push_back(t);
    Finish(s);
    auto& beats = s.tracks[0].staves[0].bars[0].voices[0].beats;
    beats.clear();
    for (int i = 0; i < 4; i++) {
        Beat b;
        Note n;
        n.string = 4;  // G (strings count from the lowest: E A D G B E)
        n.fret = i;
        b.notes.push_back(n);
        beats.push_back(b);
    }
    Finish(s);
    return s;
}

Caret at(int beat, int string) {
    Caret c;
    c.beat = beat;
    c.string = string;
    return c;
}

const Beat& beat(const Score& s, int bar, int i) { return s.tracks[0].staves[0].bars[size_t(bar)].voices[0].beats[size_t(i)]; }

}  // namespace

void RunEditTests() {
    {
        // Alt+Up: G string fret 2 (A) moves to the B string as fret -2: refused.
        Score s = guitar();
        Caret c = at(2, 4);
        CHECK(!MoveString(s, c, +1));
        // Alt+Down: to the D string, fret 7, same pitch.
        CHECK(MoveString(s, c, -1));
        CHECK_EQ(c.string, 3);
        CHECK_EQ(beat(s, 0, 2).notes[0].string, 3);
        CHECK_EQ(beat(s, 0, 2).notes[0].fret, 7);
        // And back up.
        CHECK(MoveString(s, c, +1));
        CHECK_EQ(beat(s, 0, 2).notes[0].fret, 2);
    }
    {
        // A taken string refuses.
        Score s = guitar();
        CHECK(SetFret(s, at(3, 3), 5));
        Caret c = at(3, 4);
        CHECK(!MoveString(s, c, -1));
    }
    {
        // Frets: change, add, delete; a placeholder becomes a beat.
        Score s = guitar();
        CHECK(SetFret(s, at(0, 4), 12));
        CHECK_EQ(beat(s, 0, 0).notes[0].fret, 12);
        CHECK(!SetFret(s, at(0, 4), 12));  // nothing to change
        CHECK(SetFret(s, at(0, 1), 3));
        CHECK_EQ(beat(s, 0, 0).notes.size(), size_t(2));
        CHECK(DeleteNote(s, at(0, 1)));
        CHECK_EQ(beat(s, 0, 0).notes.size(), size_t(1));
        CHECK(!DeleteNote(s, at(0, 1)));
        CHECK(!SetFret(s, at(0, 4), kMaxFret + 1));
        Caret empty;
        empty.bar = 1;
        empty.string = 6;
        CHECK(beat(s, 1, 0).empty);
        CHECK(SetFret(s, empty, 0));
        CHECK(!beat(s, 1, 0).empty);
    }
    {
        // Durations and the bar check.
        Score s = guitar();
        CHECK(!BadBars(s)[0]);
        CHECK(ChangeDuration(s, at(0, 4), +1));
        CHECK_EQ(beat(s, 0, 0).duration, 8);
        CHECK(BadBars(s)[0]);
        CHECK(ToggleDot(s, at(0, 4)));
        CHECK(ChangeDuration(s, at(0, 4), -1));
        CHECK_EQ(beat(s, 0, 1).start, 1440);  // a dotted quarter
        CHECK(ToggleDot(s, at(0, 4)));
        CHECK(!BadBars(s)[0]);
        CHECK(ToggleTriplet(s, at(0, 4)));
        CHECK_EQ(beat(s, 0, 0).ticks, 640);
        CHECK(ToggleTriplet(s, at(0, 4)));
    }
    {
        // Insert and delete beats.
        Score s = guitar();
        CHECK(InsertBeat(s, at(1, 4)));
        CHECK_EQ(s.tracks[0].staves[0].bars[0].voices[0].beats.size(), size_t(5));
        CHECK(beat(s, 0, 1).IsRest());
        Caret c = at(1, 4);
        CHECK(DeleteBeat(s, c));
        CHECK_EQ(beat(s, 0, 1).notes[0].fret, 1);
    }
    {
        // Techniques: hammer-ons need a note after; ties take the fret before.
        Score s = guitar();
        CHECK(ToggleEffect(s, at(0, 4), Effect::HammerPull));
        CHECK(beat(s, 0, 0).notes[0].hammerPullOrigin);
        CHECK(beat(s, 0, 1).notes[0].hammerPullDestination);
        CHECK(ToggleEffect(s, at(1, 4), Effect::Tie));
        CHECK(beat(s, 0, 1).notes[0].tieDestination);
        CHECK_EQ(beat(s, 0, 1).notes[0].fret, 0);
        CHECK(ToggleEffect(s, at(2, 4), Effect::Bend));
        CHECK(beat(s, 0, 2).notes[0].HasBend());
        CHECK(ToggleEffect(s, at(2, 4), Effect::Bend));  // full → half
        CHECK(beat(s, 0, 2).notes[0].HasBend());
        CHECK(ToggleEffect(s, at(2, 4), Effect::Bend));  // half → none
        CHECK(!beat(s, 0, 2).notes[0].HasBend());
        CHECK(ToggleEffect(s, at(3, 4), Effect::PalmMute));
        CHECK(beat(s, 0, 3).notes[0].palmMute);
        CHECK(!ToggleEffect(s, at(0, 4), Effect::Dead) || beat(s, 0, 0).notes[0].dead);
    }
    {
        // Undo and redo, with the caret.
        Score s = guitar();
        History h;
        Caret c = at(2, 4);
        h.Before(s, c);
        bool ok = MoveString(s, c, -1);
        h.Commit(ok, c);
        CHECK(h.CanUndo());
        CHECK_EQ(h.Version(), 1);
        Caret back;
        CHECK(h.Undo(s, back));
        CHECK_EQ(beat(s, 0, 2).notes[0].string, 4);
        CHECK_EQ(back.string, 4);
        CHECK_EQ(h.Version(), 0);
        CHECK(h.Redo(s, back));
        CHECK_EQ(beat(s, 0, 2).notes[0].fret, 7);
        CHECK_EQ(back.string, 3);
        // A failed edit isn't recorded.
        h.Before(s, back);
        h.Commit(false, back);
        CHECK_EQ(h.Version(), 1);
        // Saved, undone, then a different edit: not the saved state.
        int saved = h.Version();
        CHECK(h.Undo(s, back));
        h.Before(s, back);
        h.Commit(SetFret(s, back, 9), back);
        CHECK(h.Version() != saved);
    }
    {
        // A technique key on a chord (caret on no note) changes every note.
        Score s = guitar();
        CHECK(SetFret(s, at(0, 3), 2));
        CHECK(ToggleEffect(s, at(0, 6), Effect::Vibrato));
        CHECK(beat(s, 0, 0).notes[0].vibrato);
        CHECK(beat(s, 0, 0).notes[1].vibrato);
    }
    {
        // Tied notes move string together; deleting a tie's first note
        // leaves the next one standing alone, same fret.
        Score s = guitar();
        CHECK(SetFret(s, at(1, 4), 2));  // beat 1 is fret 2 now
        CHECK(ToggleEffect(s, at(2, 4), Effect::Tie));
        CHECK(beat(s, 0, 2).notes[0].tieDestination);
        Caret c = at(2, 4);
        CHECK(MoveString(s, c, -1));
        CHECK_EQ(beat(s, 0, 1).notes[0].string, 3);
        CHECK_EQ(beat(s, 0, 2).notes[0].string, 3);
        CHECK_EQ(beat(s, 0, 2).notes[0].fret, 7);
        CHECK(beat(s, 0, 2).notes[0].tieDestination);
        CHECK(DeleteNote(s, at(1, 3)));
        CHECK(!beat(s, 0, 2).notes[0].tieDestination);
        CHECK_EQ(beat(s, 0, 2).notes[0].fret, 7);
    }
    {
        // Caret moves wrap across bars.
        Score s = guitar();
        Caret c = at(3, 4);
        CaretNextBeat(s, c, +1);
        CHECK_EQ(c.bar, 1);
        CHECK_EQ(c.beat, 0);
        CaretNextBeat(s, c, -1);
        CHECK_EQ(c.bar, 0);
        CHECK_EQ(c.beat, 3);
    }
}
