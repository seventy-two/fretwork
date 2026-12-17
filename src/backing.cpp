#include "backing.h"

#include <algorithm>
#include <cmath>

#include "miniaudio/miniaudio.h"

namespace fw {

namespace {

constexpr int kGrain = 2 * Backing::kHop;  // a grain: two hops, half overlapping each neighbour
constexpr int kSearch = 384;               // how far a grain may be nudged, in frames

// A periodic Hann window: two of them half overlapped add up to one.
const std::vector<float>& window() {
    static const std::vector<float> w = [] {
        std::vector<float> v(kGrain);
        for (int i = 0; i < kGrain; i++) v[size_t(i)] = 0.5f - 0.5f * std::cos(2 * 3.14159265358979f * float(i) / kGrain);
        return v;
    }();
    return w;
}

}  // namespace

std::vector<int16_t> Resample(const std::vector<int16_t>& pcm, int from, int to) {
    if (from == to || pcm.empty()) return pcm;
    ma_resampler_config cfg = ma_resampler_config_init(ma_format_s16, 2, ma_uint32(from), ma_uint32(to), ma_resample_algorithm_linear);
    cfg.linear.lpfOrder = 8;
    ma_resampler r;
    if (ma_resampler_init(&cfg, nullptr, &r) != MA_SUCCESS) return {};
    ma_uint64 inFrames = pcm.size() / 2, outFrames = 0;
    ma_resampler_get_expected_output_frame_count(&r, inFrames, &outFrames);
    std::vector<int16_t> out(size_t(outFrames + 16) * 2);
    ma_uint64 in = inFrames, made = outFrames + 16;
    ma_resampler_process_pcm_frames(&r, pcm.data(), &in, out.data(), &made);
    ma_resampler_uninit(&r, nullptr);
    out.resize(size_t(made) * 2);
    return out;
}

void Backing::Set(std::shared_ptr<const std::vector<int16_t>> pcm, int rate) {
    pcm_ = std::move(pcm);
    rate_ = rate > 0 ? rate : 44100;
    frames_ = pcm_ ? long(pcm_->size() / 2) : 0;
    Reset();
}

double Backing::Length() const { return double(frames_) / rate_; }

void Backing::Reset() {
    ready_.clear();
    acc_.assign(size_t(2 * kGrain), 0.0f);
    lastGrain_ = -1;
    primed_ = false;
}

float Backing::at(long frame, int ch) const {
    if (frame < 0 || frame >= frames_) return 0;
    return float((*pcm_)[size_t(2 * frame + ch)]) * (1.0f / 32768);
}

void Backing::grain(double speed) {
    // Where the song has got to, and where the last grain would carry on
    // to: take the grain from near the first that best matches the second.
    long ideal = long(std::lround(nextAt_));
    long best = ideal;
    if (lastGrain_ >= 0) {
        const long natural = lastGrain_ + kHop;
        auto score = [&](long pos, int step) {
            double s = 0;
            for (int i = 0; i < kHop; i += step) s += double(at(pos + i, 0) + at(pos + i, 1)) * double(at(natural + i, 0) + at(natural + i, 1));
            return s;
        };
        double top = -1e300;
        for (long d = -kSearch; d <= kSearch; d += 8) {
            double s = score(ideal + d, 4);
            if (s > top) top = s, best = ideal + d;
        }
        long coarse = best;
        for (long d = -7; d <= 7; d++) {
            double s = score(coarse + d, 2);
            if (s > top) top = s, best = coarse + d;
        }
    }
    const auto& w = window();
    for (int i = 0; i < kGrain; i++)
        for (int c = 0; c < 2; c++) acc_[size_t(2 * i + c)] += w[size_t(i)] * at(best + i, c);
    // The first hop is now complete: hand it on, and slide the rest down.
    ready_.insert(ready_.end(), acc_.begin(), acc_.begin() + 2 * kHop);
    std::copy(acc_.begin() + 2 * kHop, acc_.end(), acc_.begin());
    std::fill(acc_.end() - 2 * kHop, acc_.end(), 0.0f);
    lastGrain_ = best;
    nextAt_ += kHop * speed;
}

void Backing::Render(float* out, unsigned n, double t, double speed, float gain) {
    if (Empty() || gain <= 0) return;
    const double want = t * rate_;
    if (std::fabs(speed - 1) < 1e-4) {
        // Full speed: straight through.
        Reset();
        const long f0 = long(std::floor(want + 0.5));
        for (unsigned i = 0; i < n; i++)
            for (int c = 0; c < 2; c++) out[2 * i + unsigned(c)] += gain * at(f0 + long(i), c);
        return;
    }
    // Stretched: start afresh after a seek or a change from full speed
    // (when what's in hand isn't where the song is).
    if (!primed_ || std::fabs(readyAt_ - want) > 0.05 * rate_) {
        Reset();
        primed_ = true;
        nextAt_ = want - kHop * speed;  // the first grain only fades in
        readyAt_ = want - kHop * speed;
        grain(speed);
        ready_.erase(ready_.begin(), ready_.begin() + 2 * kHop);
        readyAt_ = want;
    }
    while (ready_.size() < size_t(2 * n)) grain(speed);
    for (unsigned i = 0; i < 2 * n; i++) out[i] += gain * ready_[i];
    ready_.erase(ready_.begin(), ready_.begin() + long(2 * n));
    readyAt_ += n * speed;
}

}  // namespace fw
