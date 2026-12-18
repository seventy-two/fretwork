// Tests for playing along with a recording: reading its audio, the sync
// map from its points, warping a sequence to it, and tapping out bars.
#include <cmath>
#include <cstring>
#include <vector>

#include "sync.h"
#include "tests.h"

using namespace fw;

namespace {

bool near(double a, double b, double eps = 1e-6) { return std::fabs(a - b) < eps; }

// A WAV file: mono 16-bit at rate, a second of a 440 Hz tone.
std::vector<uint8_t> wav(int rate) {
    const int frames = rate;
    std::vector<uint8_t> b;
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) b.push_back(uint8_t(v >> (8 * i))); };
    auto u16 = [&](uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); };
    auto tag = [&](const char* s) { b.insert(b.end(), s, s + 4); };
    tag("RIFF");
    u32(36 + uint32_t(frames) * 2);
    tag("WAVE");
    tag("fmt ");
    u32(16);
    u16(1);
    u16(1);
    u32(uint32_t(rate));
    u32(uint32_t(rate) * 2);
    u16(2);
    u16(16);
    tag("data");
    u32(uint32_t(frames) * 2);
    for (int f = 0; f < frames; f++) u16(uint16_t(int16_t(8000 * std::sin(2 * 3.14159265358979 * 440 * f / rate))));
    return b;
}

// Four plays of two seconds (a bar of 1920 ticks at 120), a note in each.
Sequence fourBars() {
    Sequence s;
    for (int j = 0; j < 4; j++) {
        Play p;
        p.bar = j;
        p.tick = 1920 * j;
        p.ticks = 1920;
        p.sec = 2.0 * j;
        p.endSec = 2.0 * (j + 1);
        s.plays.push_back(p);
        Event e;
        e.time = 2.0 * j + 1;
        s.events.push_back(e);
    }
    s.tempo.push_back({0, 0, 2.0 / 1920});
    s.length = 8;
    return s;
}

void testDecode() {
    std::vector<int16_t> pcm;
    std::string err;
    CHECK(DecodeAudio(wav(22050), 44100, pcm, err));
    // A second at the player's rate, the one channel on both sides.
    CHECK(std::abs(int(pcm.size() / 2) - 44100) < 64);
    CHECK(pcm.size() > 200 && pcm[200] == pcm[201]);
    std::vector<uint8_t> junk(4096, 0x5A);
    CHECK(!DecodeAudio(junk, 44100, pcm, err));
    CHECK(!err.empty());
    CHECK(IsAudioFile("C:\\Music\\Song.MP3"));
    CHECK(IsAudioFile("a.flac") && IsAudioFile("a.ogg") && IsAudioFile("a.wav"));
    CHECK(!IsAudioFile("a.gp5") && !IsAudioFile("mp3"));
}

void testRecTimes() {
    const std::vector<double> starts{0, 2, 4, 6, 8};
    // No points: the recording starts with the song.
    CHECK(RecTimes(starts, {}) == starts);
    // One: moved, at the tab's tempo.
    auto one = RecTimes(starts, {{1, 10.5}});
    CHECK(near(one[0], 8.5) && near(one[1], 10.5) && near(one[4], 16.5));
    // Two: stretched between, and on past both ends at that stretch.
    auto two = RecTimes(starts, {{3, 13}, {1, 10}});
    CHECK(near(two[1], 10) && near(two[2], 11.5) && near(two[3], 13));
    CHECK(near(two[0], 8.5) && near(two[4], 14.5));
    // Three: each stretch of its own, the last carried on.
    auto three = RecTimes(starts, {{0, 1}, {1, 3}, {2, 6}});
    CHECK(near(three[1], 3) && near(three[2], 6) && near(three[3], 9) && near(three[4], 12));
    // A point out of order in time is left out, not run backwards.
    auto bad = RecTimes(starts, {{0, 5}, {1, 4}});
    CHECK(near(bad[1], 7));
}

void testWarp() {
    Sequence s = fourBars();
    // Bars of three seconds, starting 5 s into the recording.
    const std::vector<double> rec{5, 8, 11, 14, 17};
    WarpSequence(s, {0, 1, 2, 3}, rec);
    CHECK(near(s.plays[1].sec, 3) && near(s.plays[3].endSec, 12));
    CHECK(near(s.events[0].time, 1.5) && near(s.events[2].time, 7.5));
    CHECK(near(s.length, 12));
    // The tempo map agrees with the plays, so seeking to a tick lands right.
    CHECK(near(s.TickToSec(1920 * 2), 6));
    CHECK(near(s.TickToSec(1920 * 2 + 960), 7.5));
    CHECK(near(s.SecToTick(7.5), 1920 * 2 + 960));
    // A stretch that changes from bar to bar.
    Sequence u = fourBars();
    WarpSequence(u, {0, 1, 2, 3}, {0, 2, 5, 7, 9});
    CHECK(near(u.plays[2].sec, 5) && near(u.events[1].time, 3.5));
    CHECK(near(u.TickToSec(1920 + 960), 3.5));
    // A loop's own sequence of plays (bar 2 then bar 0) keeps their lengths.
    Sequence l = fourBars();
    l.plays.resize(2);
    l.plays[1].bar = 0;
    WarpSequence(l, {2, 0}, {0, 2, 5, 7, 9});
    CHECK(near(l.plays[0].endSec, 2) && near(l.plays[1].endSec, 4));
}

void testTapper() {
    const std::vector<double> starts{0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20};
    // Steady taps, a little off each way: one a bar, smoothed.
    Tapper t;
    t.Start(1, starts, starts);
    const double wobble[] = {0.02, -0.03, 0.01, -0.02, 0.03, 0};
    for (int i = 0; i < 6; i++) CHECK_EQ(t.Tap(30 + 2.2 * i + wobble[i]), 1 + i);
    auto pts = t.Finish();
    CHECK_EQ(int(pts.size()), 6);
    double worst = 0;
    for (int i = 0; i < 6; i++) worst = std::max(worst, std::fabs(pts[size_t(i)].rec - (30 + 2.2 * i)));
    CHECK(worst < 0.025);
    // A missed bar is skipped over; a double tap is dropped.
    t.Start(0, starts, starts);
    CHECK_EQ(t.Tap(1), 0);
    CHECK_EQ(t.Tap(3), 1);
    CHECK_EQ(t.Tap(3.1), -1);
    CHECK_EQ(t.Tap(7.05), 3);
    CHECK_EQ(t.Next(), 4);
    t.Cancel();
    CHECK(!t.Active());
    // Taps replace the points in their span only.
    auto merged = Merge({{0, 1}, {3, 9}, {8, 20}}, {{2, 5}, {3, 7}, {4, 9}});
    CHECK_EQ(int(merged.size()), 5);
    CHECK(merged[2].play == 3 && near(merged[2].rec, 7));
    CHECK(merged.back().play == 8);
}

}  // namespace

void RunSyncTests() {
    testDecode();
    testRecTimes();
    testWarp();
    testTapper();
}
