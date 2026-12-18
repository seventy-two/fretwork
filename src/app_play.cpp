// Playing: the sequence and what of it is played, the loop and its
// speeding up, and the position the views draw at.
#include "app.h"

#include <algorithm>
#include <cmath>

namespace fw {

// wantedOrder is the bars to play on their own: the selection, in written
// order, when the song never plays them in a row (two endings, say);
// otherwise none, and the whole song is played.
std::vector<BarPlay> App::wantedOrder() const {
    if (!vs_.hasSelection || vs_.selTo <= vs_.selFrom) return {};
    int barA = barOfTick(vs_.selFrom), barB = barOfTick(vs_.selTo - 1);
    const auto& order = songOrder_;
    for (size_t pb = 0; pb < order.size(); pb++) {
        if (order[pb].bar != barB) continue;
        for (size_t pa = pb + 1; pa-- > 0;) {
            int bar = order[pa].bar;
            if (bar < barA || bar > barB) break;
            if (bar == barA) return {};
        }
    }
    std::vector<BarPlay> out;
    for (int b = barA; b <= barB; b++) out.push_back({b, 0, 0});
    return out;
}

void App::loadSequence(bool keepPlace) {
    double pos = player_.Position();
    bool playing = player_.Playing();
    songOrder_ = PlayOrder(score_);
    selOrder_ = wantedOrder();
    seq_ = BuildSequence(score_, selOrder_.empty() ? nullptr : &selOrder_);
    seqStamp_++;
    if (keepPlace && playing) player_.Reload(seq_, std::min(pos, seq_.length));
    else player_.Load(seq_);
    applyMix();
    player_.SetTranspose(transpose_);
    player_.SetSpeed(speed_);
    applyRange();
    if (keepPlace) {
        if (!playing) player_.Seek(std::min(pos, seq_.length));
    } else if (vs_.hasSelection) {
        player_.Seek(secOfTick(vs_.selFrom));
    } else if (caret_.bar > 0) {
        seekTick(score_.masterBars[size_t(caret_.bar)].start);
    }
}

void App::applyMix() {
    for (size_t t = 0; t < score_.tracks.size(); t++) {
        auto it = view_.mix.find(int(t));
        player_.SetMix(int(t), it != view_.mix.end() ? it->second : Mix());
    }
    auto rec = view_.mix.find(-1);
    player_.SetRecordingMix(rec != view_.mix.end() ? rec->second : Mix());
}

int App::barOfTick(int tick) const {
    const auto& mbs = score_.masterBars;
    auto it = std::upper_bound(mbs.begin(), mbs.end(), tick, [](int t, const MasterBar& m) { return t < m.start; });
    return std::max(0, int(it - mbs.begin()) - 1);
}

double App::secOfTick(int tick) const {
    if (seq_.plays.empty()) return 0;
    int bar = barOfTick(tick);
    int from = std::max(0, seq_.PlayAt(player_.Position()));
    int play = seq_.FirstPlayOf(bar, vs_.hasSelection ? 0 : from);
    if (play < 0) play = seq_.FirstPlayOf(bar, 0);
    if (play < 0) return 0;
    return seq_.SecOf(play, tick - score_.masterBars[size_t(bar)].start);
}

void App::seekTick(int tick) { player_.Seek(secOfTick(tick)); }

// selectionSpan finds when the selection plays: a run of plays from bar
// A to bar B that stays inside A..B (so a repeat or jump in between
// doesn't drag other bars in), preferring the run the playhead is in.
// Falls back to bar A's first play and the next play of B after it.
bool App::selectionSpan(double& a, double& b) const {
    if (!vs_.hasSelection || vs_.selTo <= vs_.selFrom) return false;
    int barA = barOfTick(vs_.selFrom), barB = barOfTick(vs_.selTo - 1);
    int offA = vs_.selFrom - score_.masterBars[size_t(barA)].start;
    int offB = vs_.selTo - score_.masterBars[size_t(barB)].start;
    double pos = player_.Position();
    std::vector<std::pair<double, double>> runs;
    const int n = int(seq_.plays.size());
    for (int pb = 0; pb < n; pb++) {
        if (seq_.plays[size_t(pb)].bar != barB) continue;
        for (int pa = pb; pa >= 0; pa--) {
            int bar = seq_.plays[size_t(pa)].bar;
            if (bar < barA || bar > barB) break;
            if (bar == barA) {
                double x = seq_.SecOf(pa, offA), y = seq_.SecOf(pb, offB);
                if (y > x) runs.push_back({x, y});
                break;
            }
        }
    }
    for (const auto& r : runs)
        if (pos >= r.first - 1e-6 && pos < r.second) {
            a = r.first, b = r.second;
            return true;
        }
    if (!runs.empty()) {
        a = runs[0].first, b = runs[0].second;
        return true;
    }
    int playA = seq_.FirstPlayOf(barA, 0);
    int playB = playA >= 0 ? seq_.FirstPlayOf(barB, playA) : -1;
    if (playA < 0 || playB < 0) return false;
    a = seq_.SecOf(playA, offA), b = seq_.SecOf(playB, offB);
    return b > a;
}

// selectionStart is where playing starts again: the selection's start, or
// the song's.
double App::selectionStart() const {
    double a = 0, b = 0;
    return selectionSpan(a, b) ? a : 0;
}

void App::applyRange() {
    if (!loaded_) return;
    // A selection the song doesn't play in a row gets a sequence of its own.
    auto want = wantedOrder();
    auto bars = [](const std::vector<BarPlay>& o) {
        std::vector<int> b;
        for (const auto& p : o) b.push_back(p.bar);
        return b;
    };
    if (bars(want) != bars(selOrder_)) {
        bool playing = player_.Playing();
        selOrder_ = want;
        seq_ = BuildSequence(score_, selOrder_.empty() ? nullptr : &selOrder_);
        seqStamp_++;
        player_.Load(seq_);
        applyMix();
        player_.SetTranspose(transpose_);
        player_.SetSpeed(speed_);
        double a = 0, b = 0;
        player_.SetRange(0, 0, loop_);
        player_.Seek(selectionSpan(a, b) ? a : 0);
        if (playing) player_.Play();
    }
    double a = 0, b = 0;
    if (selectionSpan(a, b)) player_.SetRange(a, b, loop_);
    else player_.SetRange(0, 0, loop_);
}

void App::togglePlay() {
    if (!loaded_) return;
    if (player_.Playing()) {
        player_.Pause();
        return;
    }
    double a = 0, b = 0;
    if (selectionSpan(a, b)) {
        double pos = player_.Position();
        if (pos < a - 1e-6 || pos >= b - 1e-3) player_.Seek(a);
    } else if (player_.Position() >= seq_.length - 0.01) {
        player_.Seek(0);
    }
    lastLoops_ = 0;
    if (rampOn_ && loop_) {
        speed_ = rampStart_;
        player_.SetSpeed(speed_);
    }
    player_.Play();
}

void App::stop() {
    player_.Pause();
    player_.Seek(selectionStart());
    followSystem_ = -1;
    if (!vs_.hasSelection) wantScrollY_ = 0;
}

void App::speedRamp() {
    if (!rampOn_ || !player_.Playing()) return;
    int loops = player_.Loops();
    if (loops != lastLoops_) {
        lastLoops_ = loops;
        speed_ = std::min(rampTarget_, speed_ + rampStep_);
        player_.SetSpeed(speed_);
    }
}

void App::Advance(double dt) {
    if (audio_) return;
    unsigned frames = unsigned(std::min(dt, 0.25) * Player::kRate);
    static std::vector<float> buf;
    buf.resize(size_t(frames) * 2);
    if (frames) player_.Render(buf.data(), frames);
}

// smoothPosition is the player's position for drawing. The audio thread moves
// it a whole buffer at a time, so between moves it's carried on at the playing
// speed and pulled gently towards the real one; seeks and loops snap to it.
double App::smoothPosition() {
    double pos = player_.Position(), dt = std::clamp(now_ - shownAt_, 0.0, 0.1);
    shownAt_ = now_;
    if (!player_.Playing() || player_.CountingIn()) return shownPos_ = pos;
    // What's heard now, not what's just been rendered.
    pos = std::max(0.0, pos - player_.Latency() * speed_);
    double shown = shownPos_ + dt * speed_, err = pos - shown;
    if (std::fabs(err) > 0.15) shown = pos;
    else shown += err * std::min(1.0, dt * 10);
    return shownPos_ = shown;
}

}  // namespace fw
