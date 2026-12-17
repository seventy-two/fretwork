#include "edit.h"

#include <algorithm>

namespace fw {

namespace {

Staff* staffOf(Score& s, const Caret& c) {
    if (c.track < 0 || c.track >= int(s.tracks.size())) return nullptr;
    Track& t = s.tracks[size_t(c.track)];
    if (c.staff < 0 || c.staff >= int(t.staves.size())) return nullptr;
    Staff& st = t.staves[size_t(c.staff)];
    if (!Editable(st)) return nullptr;
    if (c.bar < 0 || c.bar >= int(st.bars.size())) return nullptr;
    return &st;
}

Beat* beatOf(Score& s, const Caret& c) {
    Staff* st = staffOf(s, c);
    if (!st) return nullptr;
    Bar& bar = st->bars[size_t(c.bar)];
    if (c.voice < 0 || c.voice >= int(bar.voices.size())) return nullptr;
    auto& beats = bar.voices[size_t(c.voice)].beats;
    if (c.beat < 0 || c.beat >= int(beats.size())) return nullptr;
    return &beats[size_t(c.beat)];
}

Note* noteOf(Beat& b, int string) {
    for (auto& n : b.notes)
        if (n.string == string) return &n;
    return nullptr;
}

// The beat a note was edited on stops being a placeholder.
void touch(Beat& b) {
    if (b.empty) {
        b.empty = false;
        b.duration = 4;
    }
}

}  // namespace

bool Editable(const Staff& st) { return !st.percussion && !st.tuning.empty(); }

bool SetFret(Score& s, const Caret& c, int fret) {
    Beat* b = beatOf(s, c);
    if (!b || fret < 0 || fret > kMaxFret) return false;
    const Staff& st = *staffOf(s, c);
    if (c.string < 1 || c.string > st.Strings()) return false;
    touch(*b);
    if (Note* n = noteOf(*b, c.string)) {
        if (n->fret == fret && !n->dead && !n->tieDestination) return false;
        n->fret = fret;
        n->dead = false;
        n->tieDestination = false;
        n->spell = 0;
    } else {
        Note added;
        added.string = c.string;
        added.fret = fret;
        if (!b->notes.empty()) added.dynamic = b->notes.front().dynamic;
        b->notes.push_back(added);
        std::sort(b->notes.begin(), b->notes.end(), [](const Note& a, const Note& z) { return a.string > z.string; });
    }
    Finish(s);
    return true;
}

bool DeleteNote(Score& s, const Caret& c) {
    Beat* b = beatOf(s, c);
    if (!b) return false;
    auto it = std::find_if(b->notes.begin(), b->notes.end(), [&](const Note& n) { return n.string == c.string; });
    if (it == b->notes.end()) return false;
    b->notes.erase(it);
    Finish(s);
    return true;
}

bool MoveString(Score& s, Caret& c, int dir) {
    Beat* b = beatOf(s, c);
    if (!b) return false;
    const Staff& st = *staffOf(s, c);
    Note* n = noteOf(*b, c.string);
    if (!n || n->dead) return false;
    int to = c.string + dir;
    if (to < 1 || to > st.Strings() || noteOf(*b, to)) return false;
    int pitch = st.StringPitch(c.string) + n->fret;
    int fret = pitch - st.StringPitch(to);
    if (fret < 0 || fret > kMaxFret) return false;
    n->string = to;
    n->fret = fret;
    std::sort(b->notes.begin(), b->notes.end(), [](const Note& a, const Note& z) { return a.string > z.string; });
    c.string = to;
    Finish(s);
    return true;
}

bool ChangeDuration(Score& s, const Caret& c, int dir) {
    Beat* b = beatOf(s, c);
    if (!b) return false;
    int d = dir > 0 ? b->duration * 2 : b->duration / 2;
    if (d < 1 || d > 128) return false;
    touch(*b);
    b->duration = d;
    Finish(s);
    return true;
}

bool ToggleDot(Score& s, const Caret& c) {
    Beat* b = beatOf(s, c);
    if (!b) return false;
    touch(*b);
    b->dots = b->dots ? 0 : 1;
    Finish(s);
    return true;
}

bool ToggleTriplet(Score& s, const Caret& c) {
    Beat* b = beatOf(s, c);
    if (!b) return false;
    touch(*b);
    if (b->tupletNumerator == 3 && b->tupletDenominator == 2) b->tupletNumerator = b->tupletDenominator = 1;
    else {
        b->tupletNumerator = 3;
        b->tupletDenominator = 2;
    }
    Finish(s);
    return true;
}

bool InsertBeat(Score& s, const Caret& c) {
    Beat* b = beatOf(s, c);
    if (!b) return false;
    Beat rest;
    rest.duration = b->empty ? 4 : b->duration;
    rest.dots = b->dots;
    rest.tupletNumerator = b->tupletNumerator;
    rest.tupletDenominator = b->tupletDenominator;
    auto& beats = staffOf(s, c)->bars[size_t(c.bar)].voices[size_t(c.voice)].beats;
    beats.insert(beats.begin() + c.beat, rest);
    Finish(s);
    return true;
}

bool DeleteBeat(Score& s, Caret& c) {
    Beat* b = beatOf(s, c);
    if (!b) return false;
    auto& beats = staffOf(s, c)->bars[size_t(c.bar)].voices[size_t(c.voice)].beats;
    if (beats.size() == 1) {
        if (beats[0].empty) return false;
        beats[0] = Beat();
        beats[0].empty = true;
    } else {
        beats.erase(beats.begin() + c.beat);
        if (c.beat >= int(beats.size())) c.beat = int(beats.size()) - 1;
    }
    Finish(s);
    return true;
}

bool ToggleEffect(Score& s, const Caret& c, Effect e) {
    Beat* b = beatOf(s, c);
    if (!b || b->notes.empty()) return false;
    std::vector<Note*> notes;
    if (Note* n = noteOf(*b, c.string)) notes.push_back(n);
    else
        for (auto& n : b->notes) notes.push_back(&n);
    // One state for them all: on unless the first already has it.
    const Note& f = *notes.front();
    for (Note* n : notes) {
        switch (e) {
        case Effect::HammerPull: n->hammerPullOrigin = !f.hammerPullOrigin; break;
        case Effect::Slide: n->slideOut = f.slideOut == Slide::None ? Slide::Legato : Slide::None; break;
        case Effect::Vibrato: n->vibrato = !f.vibrato; break;
        case Effect::PalmMute: n->palmMute = !f.palmMute; break;
        case Effect::Dead: n->dead = !f.dead; break;
        case Effect::Ghost: n->ghost = !f.ghost; break;
        case Effect::LetRing: n->letRing = !f.letRing; break;
        case Effect::Tie: n->tieDestination = !f.tieDestination; break;
        case Effect::Staccato: n->staccato = !f.staccato; break;
        case Effect::Accent: n->accent = f.accent == Accent::None ? Accent::Normal : Accent::None; break;
        case Effect::Bend: {
            int peak = 0;
            for (const auto& p : f.bend) peak = std::max(peak, p.value);
            int next = !f.HasBend() ? 4 : peak >= 4 ? 2 : 0;
            n->bend.clear();
            if (next) n->bend = {{0, 0}, {15, next}, {60, next}};
            break;
        }
        }
    }
    Finish(s);
    return true;
}

std::vector<bool> BadBars(const Score& s) {
    std::vector<bool> bad(s.masterBars.size(), false);
    for (const auto& t : s.tracks)
        for (const auto& st : t.staves)
            for (size_t b = 0; b < st.bars.size() && b < bad.size(); b++) {
                if (bad[b] || s.masterBars[b].freeTime) continue;
                for (const auto& v : st.bars[b].voices) {
                    bool real = false;
                    for (const auto& beat : v.beats) real |= !beat.empty;
                    if (real && VoiceTicks(v) != s.masterBars[b].Duration()) {
                        bad[b] = true;
                        break;
                    }
                }
            }
    return bad;
}

void ClampCaret(const Score& s, Caret& c) {
    if (s.tracks.empty()) return;
    c.track = std::clamp(c.track, 0, int(s.tracks.size()) - 1);
    const Track& t = s.tracks[size_t(c.track)];
    c.staff = std::clamp(c.staff, 0, int(t.staves.size()) - 1);
    const Staff& st = t.staves[size_t(c.staff)];
    c.bar = std::clamp(c.bar, 0, std::max(0, int(st.bars.size()) - 1));
    if (st.bars.empty()) return;
    const Bar& bar = st.bars[size_t(c.bar)];
    c.voice = std::clamp(c.voice, 0, std::max(0, int(bar.voices.size()) - 1));
    if (bar.voices.empty()) return;
    c.beat = std::clamp(c.beat, 0, std::max(0, int(bar.voices[size_t(c.voice)].beats.size()) - 1));
    c.string = std::clamp(c.string, 1, std::max(1, st.Strings()));
}

void CaretNextBeat(const Score& s, Caret& c, int dir) {
    ClampCaret(s, c);
    const Staff& st = s.tracks[size_t(c.track)].staves[size_t(c.staff)];
    int n = int(st.bars[size_t(c.bar)].voices[size_t(c.voice)].beats.size());
    c.beat += dir;
    if (c.beat < 0) {
        if (c.bar == 0) {
            c.beat = 0;
            return;
        }
        c.bar--;
        const Bar& pb = st.bars[size_t(c.bar)];
        c.voice = std::min(c.voice, int(pb.voices.size()) - 1);
        c.beat = int(pb.voices[size_t(c.voice)].beats.size()) - 1;
    } else if (c.beat >= n) {
        if (c.bar + 1 >= int(st.bars.size())) {
            c.beat = n - 1;
            return;
        }
        c.bar++;
        c.beat = 0;
    }
    ClampCaret(s, c);
}

void CaretNextBar(const Score& s, Caret& c, int dir) {
    c.bar += dir;
    c.beat = 0;
    ClampCaret(s, c);
}

void History::Before(const Score& s, const Caret& c) {
    pending_ = {};
    if (c.track < 0 || c.track >= int(s.tracks.size())) return;
    const Track& t = s.tracks[size_t(c.track)];
    if (c.staff < 0 || c.staff >= int(t.staves.size())) return;
    const Staff& st = t.staves[size_t(c.staff)];
    if (c.bar < 0 || c.bar >= int(st.bars.size())) return;
    pending_.track = c.track;
    pending_.staff = c.staff;
    pending_.first = std::max(0, c.bar - 3);
    int last = std::min(int(st.bars.size()) - 1, c.bar + 1);
    pending_.before.assign(st.bars.begin() + pending_.first, st.bars.begin() + last + 1);
    pending_.caretBefore = c;
    pending_.valid = true;
    score_ = &s;
}

void History::Commit(bool changed, const Caret& after) {
    if (!changed || !pending_.valid || !score_) {
        pending_ = {};
        return;
    }
    const auto& bars = score_->tracks[size_t(pending_.track)].staves[size_t(pending_.staff)].bars;
    pending_.after.assign(bars.begin() + pending_.first, bars.begin() + pending_.first + long(pending_.before.size()));
    pending_.caretAfter = after;
    undo_.push_back(std::move(pending_));
    if (undo_.size() > kMax) undo_.erase(undo_.begin());
    redo_.clear();
    pending_ = {};
    version_++;
}

bool History::Undo(Score& s, Caret& c) {
    if (undo_.empty()) return false;
    Entry e = std::move(undo_.back());
    undo_.pop_back();
    std::copy(e.before.begin(), e.before.end(), s.tracks[size_t(e.track)].staves[size_t(e.staff)].bars.begin() + e.first);
    Finish(s);
    c = e.caretBefore;
    redo_.push_back(std::move(e));
    version_--;
    return true;
}

bool History::Redo(Score& s, Caret& c) {
    if (redo_.empty()) return false;
    Entry e = std::move(redo_.back());
    redo_.pop_back();
    std::copy(e.after.begin(), e.after.end(), s.tracks[size_t(e.track)].staves[size_t(e.staff)].bars.begin() + e.first);
    Finish(s);
    c = e.caretAfter;
    undo_.push_back(std::move(e));
    version_++;
    return true;
}

}  // namespace fw
