// Saving a score as a Guitar Pro 7/8 file (.gp: a zip holding
// Content/score.gpif).
//
// A score read from a .gp or .gpx keeps its score.gpif: only the bars,
// voices, beats, notes and rhythms are written again, and every beat and
// note that wasn't edited is copied from the original as it was, so
// whatever Shredline doesn't model (sounds, RSE, layout, ornaments …)
// survives. A score from GP3–5 is written whole, as alphaTab does.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "model.h"

namespace fw {

// WriteGpif is the score.gpif for a score.
std::string WriteGpif(const Score& s);

// WriteGp is a whole .gp file. original, if given, is the .gp the score
// came from: its other entries (stylesheet, layout, preferences) are
// carried over.
std::vector<uint8_t> WriteGp(const Score& s, const std::vector<uint8_t>* original = nullptr);

}  // namespace fw
