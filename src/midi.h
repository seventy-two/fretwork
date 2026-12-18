// Standard MIDI Files (.mid) read into a score.
//
// A MIDI file times notes in ticks against a tempo map; it has no note
// values, voices, staves or fingering. The score keeps the file's bars
// (its time signatures) and tempo map, and works the rest out:
//
//  - each track and channel with notes becomes a track: guitars and
//    basses as tab, fingered (fingering.h); keyboards as a grand staff;
//    channel 10 as a drum staff; anything else as one staff of notation;
//  - a part is taken as written (its onsets all but exactly on a grid, as
//    notation programs export them) or played (a performance, or a
//    transcription of a recording). Written onsets go on the grid that
//    holds their beat, straight or triplet, as for Rocksmith songs; played
//    ones on the coarsest grid that still tells them apart, so a loose
//    eighth reads as an eighth;
//  - notes starting together (within a few ms) make a chord, and lengths
//    are written as note values, tied within and across bars. A note let
//    go a little before the next lasts to it; one played short is
//    staccato, not a short note and a row of rests;
//  - a note still held when others start goes in a second voice (on tab,
//    which has one voice, it's marked let ring);
//  - where an onset isn't exactly on its step, hidden tempo changes bend
//    the score's time between steps so that the step sounds when the note
//    did. Playback follows the file to the millisecond however coarsely
//    the rhythm is written; only notes that share a step (a rolled chord,
//    two parts playing "together") are averaged.
//
// Not read: pitch bends, the sustain pedal, lyrics, and changes of
// program, volume or pan after the first.
#pragma once

#include <cstdint>
#include <vector>

#include "model.h"

namespace fw {

// ReadMidi reads a Standard MIDI File (format 0, 1 or 2, RIFF-wrapped or
// not) into a score. It throws FormatError if the data isn't one or holds
// no notes. A file cut short is read as far as it goes.
Score ReadMidi(const std::vector<uint8_t>& data);

// A note as the file times it, for tools and tests to check playback
// against: the score track ReadMidi puts it in, and when it starts and
// stops in seconds.
struct MidiNoteTime {
    int track = 0;
    int key = 0;
    double on = 0, off = 0;
};
std::vector<MidiNoteTime> MidiNoteTimes(const std::vector<uint8_t>& data);

// MidiGrid is how a beat is divided, from the onsets in it (fractions of
// the beat, 0–1). In a part written on a grid it's RsGrid's answer, the
// grid that holds them all closely; in a played part (or where no grid
// does) the coarsest that still tells them apart and moves none by more
// than furthest (a fraction of the beat), dividing the beat in up to
// finest (4 at least): onsets too close for that share a step. A played
// onset from just before the beat is given as a small negative fraction.
int MidiGrid(const std::vector<double>& onsets, bool played = false, double furthest = 1, int finest = 16);

// DynamicOfVelocity is the dynamic nearest a key velocity (1–127), on the
// scale notes are played back with.
Dynamic DynamicOfVelocity(int velocity);

// GmInstrumentName is General MIDI's name for a program (0–127).
const char* GmInstrumentName(int program);

}  // namespace fw
