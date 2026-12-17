// The order bars are played in: repeats, alternate endings and the jumps
// (D.C., D.S., coda, fine) followed. A port of alphaTab's
// MidiPlaybackController, so playback matches alphaTab's and Guitar Pro's.
#pragma once

#include <vector>

#include "model.h"

namespace fw {

struct BarPlay {
    int bar = 0;         // the master bar
    int occurrence = 0;  // 0 the first time it's played, 1 the second …
    int tick = 0;        // where it starts in played ticks
};

// PlayOrder lists the bar plays of a whole score.
std::vector<BarPlay> PlayOrder(const Score& score);

}  // namespace fw
