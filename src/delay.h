// The sound delay: what's drawn is held back by as long as the sound takes
// to be heard (the output's own buffering, plus what Bluetooth headphones
// and the like add that the app can't see), so a note reaches the line as
// it sounds. Also the sums behind setting that delay by ear. No drawing
// here, so the tests can check it.
#pragma once

#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>

namespace fw {

// DelayLine remembers where the player has been for the last second or
// so, and says where it was a moment ago: what's being heard now. Going by
// the clock rather than taking a length off the position gets the joins
// right: after pressing play or jumping somewhere, nothing new is heard
// until the delay has passed, and when a loop comes round its last notes
// are still sounding.
class DelayLine {
public:
    // Push notes that at time t (seconds on any steady clock) the player
    // had got to pos (seconds of song).
    void Push(double t, double pos) {
        bool jump = false;
        if (!s_.empty()) {
            // The player moves a buffer at a time, so a step forward is
            // only a jump if it's far more than the time gone by.
            const double moved = pos - s_.back().pos, gone = std::max(0.0, t - s_.back().t);
            jump = moved < -1e-9 || moved > gone * 2 + 0.25;
        }
        s_.push_back({t, pos, jump});
        // One older than what could be asked for is kept, to run on from.
        while (s_.size() > 2 && s_[1].t < t - kKept) s_.pop_front();
    }

    // At is where the player was at time t. Between two times noted it
    // runs evenly from one place to the next; up to a jump it stays where
    // it was. Before the first time noted it's the first place (nothing
    // before that has been heard), after the last the last.
    double At(double t) const {
        if (s_.empty()) return 0;
        if (t <= s_.front().t) return s_.front().pos;
        if (t >= s_.back().t) return s_.back().pos;
        auto next = std::upper_bound(s_.begin(), s_.end(), t, [](double v, const Sample& s) { return v < s.t; });
        const Sample& a = *(next - 1);
        const Sample& b = *next;
        if (b.jump || b.t <= a.t) return a.pos;
        return a.pos + (b.pos - a.pos) * (t - a.t) / (b.t - a.t);
    }

    // Shown is the place to draw at time now, when the player has got to
    // pos and what it plays is heard lag seconds later (speed is how many
    // seconds of song a second plays). A lag below nothing draws ahead of
    // the player. After a gap in the calls (playing stopped, the window
    // hidden) it starts afresh.
    double Shown(double now, double pos, double lag, double speed) {
        if (!s_.empty() && (now - s_.back().t > kGap || now < s_.back().t)) s_.clear();
        Push(now, pos);
        if (lag <= 0) return pos - lag * speed;
        return At(now - lag);
    }

    void Clear() { s_.clear(); }
    bool Empty() const { return s_.empty(); }

    static constexpr double kKept = 1.5;  // seconds remembered: more than any lag
    static constexpr double kGap = 0.25;  // a gap in the calls that starts it afresh

private:
    struct Sample {
        double t, pos;
        bool jump;  // the player jumped here: a seek, or a loop coming round
    };
    std::deque<Sample> s_;
};

// Bounce is how high (0 on the ground, 1 at the top) a ball is that lands
// once a beat, at clock seconds: the delay test's ball, which lands as
// each click should be heard.
inline double Bounce(double clock, double beat) {
    const double p = clock / beat - std::floor(clock / beat);
    return 4 * p * (1 - p);
}

// TapDelay is the delay (ms) that taps along to a steady click say the
// sound has. Each tap is where the click's clock stood when it was made,
// in seconds, the output's own latency already taken off: a click sounds
// at every whole beat, so a tap's distance past one is how late the click
// was heard. The taps are averaged round the beat (one just before a
// click and one just after are close, not a beat apart), the answer is
// the one within [lo, lo + beat) to the nearest 5 ms, and it's kept to
// lo..hi.
inline int TapDelay(const std::vector<double>& taps, double beat, int lo, int hi) {
    if (taps.empty() || beat <= 0) return std::clamp(0, lo, hi);
    const double turn = 6.283185307179586;
    double sx = 0, sy = 0;
    for (double t : taps) {
        sx += std::cos(t / beat * turn);
        sy += std::sin(t / beat * turn);
    }
    double sec = std::atan2(sy, sx) / turn * beat;
    while (sec < lo / 1000.0 - 1e-9) sec += beat;
    while (sec >= lo / 1000.0 + beat) sec -= beat;
    return std::clamp(int(std::lround(sec * 1000 / 5)) * 5, lo, hi);
}

}  // namespace fw
