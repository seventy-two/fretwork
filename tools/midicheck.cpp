// midicheck reads MIDI files as scores and checks them against the files'
// own timing: every bar's voices add up, and each note sounds in playback
// when the file has it.
//   midicheck [-v] <file.mid>...
//   midicheck -o <file.mid>     the file's onsets, "track key seconds" each
// Per file: tracks, bars, tempo changes (and hidden ones), then per track
// the notes, staves and voices, the notes not played (merged or left out),
// and how far onsets are from the file's: mean, worst, count over 20 ms.
// -v lists some of the notes over 20 ms out, and every track of a big file.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#include "gp.h"
#include "midi.h"
#include "sequence.h"

using namespace fw;

static std::vector<uint8_t> readFile(const char* p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

static void check(const char* path, bool verbose) {
    const auto data = readFile(path);
    const Score s = LoadScore(data);
    const Sequence q = BuildSequence(s);
    int tempos = 0, hidden = 0;
    for (const auto& mb : s.masterBars)
        for (const auto& tc : mb.tempos) (tc.hidden ? hidden : tempos)++;
    std::printf("  \"%s\"  %zu tracks, %d bars, %.1f s, tempo %.2f, %d tempo changes (+%d hidden)\n", s.title.c_str(), s.tracks.size(), s.Bars(),
                q.length, s.tempo, tempos, hidden);

    // Bars that don't add up.
    int badBars = 0;
    for (const auto& t : s.tracks)
        for (const auto& st : t.staves)
            for (size_t b = 0; b < st.bars.size(); b++)
                for (size_t v = 0; v < st.bars[b].voices.size(); v++) {
                    const Voice& voice = st.bars[b].voices[v];
                    bool empty = true;
                    for (const auto& bt : voice.beats) empty &= bt.empty;
                    if (empty || VoiceTicks(voice) == s.masterBars[b].Duration()) continue;
                    if (badBars++ < 5)
                        std::printf("  BAD BAR track %d bar %zu voice %zu: %d ticks of %d\n", t.index, b + 1, v, VoiceTicks(voice), s.masterBars[b].Duration());
                }

    // Played onsets per track and key, to match the file's against.
    std::map<std::pair<int, int>, std::vector<double>> played;
    for (const auto& e : q.events)
        if (e.type == Event::On) played[{e.channel / kStringChannels, e.key}].push_back(e.time);
    std::map<std::pair<int, int>, std::vector<double>> wanted;
    for (const auto& n : MidiNoteTimes(data)) wanted[{n.track, n.key}].push_back(n.on);
    struct Stat {
        int notes = 0, missing = 0, late = 0;
        double sum = 0, worst = 0;
    };
    std::vector<Stat> stats(s.tracks.size());
    Stat all;
    int listed = 0;
    for (auto& [key, times] : wanted) {
        std::sort(times.begin(), times.end());
        auto& have = played[key];
        Stat& st = stats[size_t(key.first)];
        for (double t : times) {
            st.notes++;
            // The nearest onset played on this key.
            auto it = std::lower_bound(have.begin(), have.end(), t);
            double err = 1e9;
            if (it != have.end()) err = std::min(err, std::fabs(*it - t));
            if (it != have.begin()) err = std::min(err, std::fabs(*(it - 1) - t));
            if (err > 0.25) {
                st.missing++;
                continue;
            }
            st.sum += err;
            st.worst = std::max(st.worst, err);
            st.late += err > 0.020;
            if (verbose && err > 0.020 && listed++ < 12) std::printf("  off: track %d key %d at %.3f s, %.1f ms out\n", key.first, key.second, t, err * 1000);
        }
    }
    for (const auto& t : s.tracks) {
        const Stat& st = stats[size_t(t.index)];
        int voices = 0, beats = 0, tied = 0, tuplets = 0;
        for (const auto& sf : t.staves)
            for (const auto& bar : sf.bars) {
                voices = std::max(voices, int(bar.voices.size()));
                for (const auto& v : bar.voices)
                    for (const auto& bt : v.beats) {
                        beats += !bt.empty;
                        tuplets += bt.tupletNumerator != bt.tupletDenominator;
                        for (const auto& n : bt.notes) tied += n.tieDestination;
                    }
            }
        const int heard = st.notes - st.missing;
        if (verbose || s.tracks.size() <= 16)
            std::printf("  %2d %-22.22s prog %3d %s%zu staff/%d voice, %d strings, %5d notes, %5d beats (%d tied notes, %d in triplets), missing %d, "
                        "onset error mean %.2f ms worst %.2f ms, %d over 20 ms\n",
                        t.index, t.name.c_str(), t.program, t.Percussion() ? "drums " : "", t.staves.size(), voices, t.Main().Strings(), st.notes, beats, tied,
                        tuplets, st.missing, heard ? st.sum / heard * 1000 : 0, st.worst * 1000, st.late);
        all.notes += st.notes, all.missing += st.missing, all.late += st.late, all.sum += st.sum;
        all.worst = std::max(all.worst, st.worst);
    }
    const int heard = all.notes - all.missing;
    std::printf("  ALL %d notes, missing %d, onset error mean %.2f ms worst %.2f ms, %d over 20 ms, %d bars don't add up\n", all.notes, all.missing,
                heard ? all.sum / heard * 1000 : 0, all.worst * 1000, all.late, badBars);
}

int main(int argc, char** argv) {
    bool verbose = false;
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "-v") == 0) {
            verbose = true;
            continue;
        }
        if (std::strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            for (const auto& n : MidiNoteTimes(readFile(argv[++i]))) std::printf("%d %d %.6f\n", n.track, n.key, n.on);
            continue;
        }
        std::printf("%s\n", argv[i]);
        try {
            check(argv[i], verbose);
        } catch (const std::exception& e) {
            std::printf("  ERROR %s\n", e.what());
        }
    }
}
