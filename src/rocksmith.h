// Rocksmith 2014 songs: a .psarc's arrangements (lead, rhythm, bass) read
// into a score, and its recording kept to play along with.
//
// An arrangement's XML times everything in seconds against the
// recording: a beat map (every beat's time, bar starts marked) and notes
// at times, with how long they ring. The score is built on the beat map,
// a bar per marked bar and a tempo per beat, so its time runs exactly
// with the recording's; notes are placed on the nearest step of a grid
// worked out beat by beat (straight or triplet), and their lengths written
// as note values, tied across bars.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "model.h"

namespace fw {

// ReadPsarc reads a Rocksmith 2014 .psarc into a score, its tracks the
// arrangements: from their XML if the archive has it for every one, else
// from the game's .sng files (sng.h), named and titled by the manifests.
// It throws FormatError if there are none.
Score ReadPsarc(const std::vector<uint8_t>& data);

// ReadRocksmithXml reads arrangements' XML into a score (for tests and
// tools): the first's beat map times them all. names are the tracks'
// names, or empty for the arrangement's own.
Score ReadRocksmithXml(const std::vector<std::string>& xml, const std::vector<std::string>& names = {});

// RsGrid is how a beat is divided: the steps notes in it are put on, the
// fewest that place every onset (fractions of the beat, 0–1) within
// tolerance of a step. Straight divisions are preferred to triplets.
int RsGrid(const std::vector<double>& onsets, double tolerance = 0.07);

// RsValues splits a length (ticks) starting at a place in a bar (ticks)
// into note values that each start where such a value can: {duration,
// dots, triplet}.
struct RsValue {
    int duration = 4, dots = 0;
    bool triplet = false;
    int Ticks() const;
};
std::vector<RsValue> RsValues(int at, int length);

}  // namespace fw
