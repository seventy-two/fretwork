// Loops kept by name with a song ("Solo", "Bridge riff"): what one is,
// the name it's given when it's made, and the bars a section covers, for
// looping one from the overview strip.
#pragma once

#include <string>
#include <vector>

#include "model.h"

namespace fw {

// A loop kept with a file: a stretch of the song, in written ticks as a
// selection is. With no name it goes by LoopName's.
struct SavedLoop {
    std::string name;
    int from = 0, to = 0;
};

// The most loops kept with one file, and the longest name, in bytes.
constexpr int kMaxLoops = 32;
constexpr size_t kLoopNameMax = 48;

// ClipLoopName is a name as it's kept: no spaces round it, and no longer
// than kLoopNameMax (cut between characters, not through one).
std::string ClipLoopName(const std::string& name);

// BarAtTick is the bar a written tick is in (the last one, past the end).
int BarAtTick(const Score& s, int tick);

// LoopBars is the bars a stretch of written ticks takes in, first to last.
void LoopBars(const Score& s, int from, int to, int& first, int& last);

// SectionBars finds the section a bar is in: its bars, first to last, and
// its name. The bars before the first section are one with no name.
// False if the song has no sections at all.
bool SectionBars(const Score& s, int bar, int& first, int& last, std::string* name = nullptr);

// LoopName names a loop by what it covers: "Solo" for the whole of a
// section, "Solo, bars 33–36" for part of one, "Verse – Chorus" for
// several, and plain "Bars 5–8" where there's no section to go by.
std::string LoopName(const Score& s, int from, int to);

// FindLoop is the loop over just those ticks, or -1.
int FindLoop(const std::vector<SavedLoop>& loops, int from, int to);

// FitLoops drops the loops a score can't have (empty, or past its end),
// as when the file has changed since they were kept.
void FitLoops(const Score& s, std::vector<SavedLoop>& loops);

}  // namespace fw
