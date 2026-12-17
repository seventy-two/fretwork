// A recording played along with the score: 16-bit stereo at the player's
// rate, read from any place in it, at any speed. Off full speed it's
// time-stretched, keeping its pitch, by WSOLA: grains of it overlapped and
// added, each taken from near where the song has got to and nudged to line
// up with the one before (the best match of their waveforms), so the
// joins don't phase or click.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace fw {

// Resample converts interleaved stereo 16-bit audio from one rate to
// another (low-passed, so nothing folds back).
std::vector<int16_t> Resample(const std::vector<int16_t>& pcm, int from, int to);

class Backing {
public:
    static constexpr int kHop = 1024;  // frames between grains (23 ms)

    // Set gives the recording: interleaved stereo frames at rate.
    void Set(std::shared_ptr<const std::vector<int16_t>> pcm, int rate);
    bool Empty() const { return !pcm_ || pcm_->empty(); }
    // Length is the recording's length in seconds.
    double Length() const;

    // Render adds n frames of the recording to out (interleaved stereo),
    // starting t seconds into it (before its start or past its end is
    // silence), played at speed, times gain.
    void Render(float* out, unsigned n, double t, double speed, float gain);
    // Reset forgets the grains in hand, after a seek.
    void Reset();

private:
    float at(long frame, int ch) const;
    void grain(double speed);

    std::shared_ptr<const std::vector<int16_t>> pcm_;
    int rate_ = 44100;
    long frames_ = 0;
    // The stretcher's state: output frames ready (interleaved), where in
    // the recording the first of them was, the grain being overlapped onto,
    // and where the last grain and the next one start.
    std::vector<float> ready_, acc_;
    double readyAt_ = 0;
    double nextAt_ = 0;
    long lastGrain_ = -1;
    bool primed_ = false;
};

}  // namespace fw
