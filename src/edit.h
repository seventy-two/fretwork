// Corrections to a score: the edits Guitar Pro's keyboard makes on the
// beat and string under the caret, each undoable. Not a composer: no
// adding bars or tracks.
#pragma once

#include <string>
#include <vector>

#include "model.h"
#include "scoreview.h"

namespace fw {

enum class Effect {
    HammerPull,
    Slide,
    Bend,  // none → full → ½ → none
    Vibrato,
    PalmMute,
    Dead,
    Ghost,
    LetRing,
    Tie,
    Staccato,
    Accent,
};

// The longest fret anything here will write.
constexpr int kMaxFret = 30;

// Editable says whether a staff's notes can be edited here: stringed
// staves with a tuning, not drums.
bool Editable(const Staff& st);

// The edits. Each returns false, changing nothing, when it can't apply
// (no note there, out of range, a staff that isn't editable). They fix
// the score up again (Finish) themselves.
bool SetFret(Score& s, const Caret& c, int fret);
bool DeleteNote(Score& s, const Caret& c);
// MoveString moves the caret's note to the next string up (+1, higher
// pitched) or down (−1), keeping its pitch, as Alt+↑/↓ in Guitar Pro.
// The caret follows it.
bool MoveString(Score& s, Caret& c, int dir);
// ChangeDuration halves (+1: an eighth from a quarter) or doubles (−1)
// the caret's beat.
bool ChangeDuration(Score& s, const Caret& c, int dir);
bool ToggleDot(Score& s, const Caret& c);
bool ToggleTriplet(Score& s, const Caret& c);
// InsertBeat puts a rest the length of the caret's beat before it;
// DeleteBeat takes the caret's beat out.
bool InsertBeat(Score& s, const Caret& c);
bool DeleteBeat(Score& s, Caret& c);
// ToggleEffect switches a technique on the caret's note, or every note
// of the beat when there's none on its string.
bool ToggleEffect(Score& s, const Caret& c, Effect e);

// MakeRest turns the beat at the caret into a rest of the same length.
bool MakeRest(Score& s, const Caret& c);

// BadBars marks the bars where some voice doesn't add up to the time
// signature (too short or too long).
std::vector<bool> BadBars(const Score& s, const std::vector<int>* tracks = nullptr);

// Caret moves: they keep it on a real beat of an editable staff.
void ClampCaret(const Score& s, Caret& c);
void CaretNextBeat(const Score& s, Caret& c, int dir);
void CaretNextBar(const Score& s, Caret& c, int dir);

// Undo works bar by bar: an entry holds the bars an edit changed, as
// they were before it.
class History {
public:
    // Before is called before an edit with the bar it'll change; Commit
    // after it, keeping the entry if the edit did something.
    void Before(const Score& s, const Caret& c);
    void Commit(bool changed, const Caret& after);
    bool Undo(Score& s, Caret& c);
    bool Redo(Score& s, Caret& c);
    // MergeNext makes the next edit part of the last one, for one undo
    // step (a second fret digit).
    void MergeNext() { mergeNext_ = true; }
    bool CanUndo() const { return !undo_.empty(); }
    bool CanRedo() const { return !redo_.empty(); }
    void Clear() {
        undo_.clear();
        redo_.clear();
        pending_ = {};
        mergeNext_ = false;
    }
    // Version names the state the edits have reached: the serial of the
    // newest edit not undone (0 for none). Every edit gets a new serial, so
    // undoing a saved edit and making a different one never looks saved.
    int Version() const { return undo_.empty() ? 0 : undo_.back().serial; }

private:
    struct Entry {
        // Finish can change bars around the edited one (a tie's fret in the
        // next bar, a hammer-on up to three bars before), so an entry holds
        // those too.
        int track = 0, staff = 0, first = 0;
        std::vector<Bar> before, after;
        Caret caretBefore, caretAfter;
        bool valid = false;
        int serial = 0;
    };
    Entry pending_;
    const Score* score_ = nullptr;
    std::vector<Entry> undo_, redo_;
    int serials_ = 0;
    bool mergeNext_ = false;
    static constexpr size_t kMax = 500;
};

}  // namespace fw
