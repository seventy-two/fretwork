// Playing along with a recording of the song from a file: decoding it,
// and the sync map that lines the tab up with it. The map is a few points,
// each the time in the recording a bar's play starts at; between them the
// tab's own tempo is stretched to fit, and past the ends it carries on at
// the nearest stretch. The sequence is then warped so its seconds are the
// recording's (less where the tab starts in it), so the recording plays
// at its own speed and the score follows it.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "sequence.h"

namespace fw {

// IsAudioFile is whether a path's an audio file a recording can be read from.
bool IsAudioFile(const std::string& path);

// DecodeAudio reads an audio file (WAV, MP3, FLAC or Ogg Vorbis) into
// interleaved stereo 16-bit frames at rate; false, with why, if it can't.
bool DecodeAudio(const std::vector<uint8_t>& bytes, int rate, std::vector<int16_t>& stereo, std::string& err);

// A sync point: the song's play (in song order, from 0) starts this many
// seconds into the recording.
struct SyncPoint {
    int play = 0;
    double rec = 0;
};

// RecTimes is when each play of the song starts in the recording, with one
// more for where the last ends: starts are the plays' starts by the tab's
// tempo (plays + 1 of them), points the sync points (any order). With no
// points the recording starts with the song.
std::vector<double> RecTimes(const std::vector<double>& starts, std::vector<SyncPoint> points);

// WarpSequence retimes a sequence to the recording: songPlay is, for each
// of its plays, the song's play it is (-1 if none), and rec the recording
// times from RecTimes. Its 0 s is then the recording's rec[0].
void WarpSequence(Sequence& seq, const std::vector<int>& songPlay, const std::vector<double>& rec);

// Tapping out the bars: each tap is a bar's first beat heard, in
// recording seconds.
class Tapper {
public:
    // Start begins at a play, which the first tap will be; starts are the
    // song's play starts by the tab's tempo, and rec its current
    // recording times (for the gaps between bars expected until there are
    // two taps to go by).
    void Start(int play, const std::vector<double>& starts, const std::vector<double>& rec);
    // Tap takes a tap: it's the next play, or one further on if a bar or
    // more's been missed; one far too soon after the last (a double tap)
    // is dropped. The play it's taken as, or -1.
    int Tap(double rec);
    bool Active() const { return active_; }
    // Next is the play the next tap's expected to be.
    int Next() const { return taps_.empty() ? first_ : taps_.back().play + 1; }
    int Count() const { return int(taps_.size()); }
    // Finish ends it and gives the taps, smoothed (each one's place in a
    // line fitted to it and its neighbours, so a hand's wobble isn't
    // copied into the tempo).
    std::vector<SyncPoint> Finish();
    void Cancel();

private:
    bool active_ = false;
    int first_ = 0;
    std::vector<double> starts_, rec_;
    std::vector<SyncPoint> taps_;
};

// Merge puts taps into a map's points: they replace any in the span of
// plays they cover.
std::vector<SyncPoint> Merge(std::vector<SyncPoint> points, const std::vector<SyncPoint>& taps);

}  // namespace fw
