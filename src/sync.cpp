#include "sync.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "backing.h"
#include "miniaudio/miniaudio.h"

#define STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis/stb_vorbis.c"

namespace fw {

bool IsAudioFile(const std::string& path) {
    auto dot = path.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = path.substr(dot + 1);
    for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    return ext == "mp3" || ext == "wav" || ext == "flac" || ext == "ogg" || ext == "oga";
}

bool DecodeAudio(const std::vector<uint8_t>& bytes, int rate, std::vector<int16_t>& stereo, std::string& err) {
    stereo.clear();
    if (bytes.size() < 16) {
        err = "the file is empty";
        return false;
    }
    if (std::memcmp(bytes.data(), "OggS", 4) == 0) {
        // Ogg Vorbis: stb_vorbis, as the Rocksmith recordings are.
        int error = 0;
        stb_vorbis* v = stb_vorbis_open_memory(bytes.data(), int(bytes.size()), &error, nullptr);
        if (!v) {
            err = "it isn't Ogg Vorbis audio that can be read (Opus isn't)";
            return false;
        }
        const stb_vorbis_info info = stb_vorbis_get_info(v);
        const int srcRate = int(info.sample_rate), ch = info.channels > 1 ? 2 : 1;  // mono is doubled
        std::vector<int16_t> two;
        std::vector<float> buf(2 * 4096);
        for (;;) {
            int got = stb_vorbis_get_samples_float_interleaved(v, ch, buf.data(), int(buf.size()));
            if (got <= 0) break;
            for (int i = 0; i < got; i++)
                for (int c = 0; c < 2; c++)
                    two.push_back(int16_t(std::lround(std::clamp(buf[size_t(i * ch + (c % ch))], -1.0f, 1.0f) * 32767)));
        }
        stb_vorbis_close(v);
        if (two.empty()) {
            err = "there's no sound in it";
            return false;
        }
        stereo = srcRate == rate ? std::move(two) : Resample(two, srcRate, rate);
        return true;
    }
    // WAV, FLAC and MP3: miniaudio's decoders, which convert to stereo at
    // the rate asked for.
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_s16, 2, ma_uint32(rate));
    ma_decoder dec;
    if (ma_decoder_init_memory(bytes.data(), bytes.size(), &cfg, &dec) != MA_SUCCESS) {
        err = "it isn't audio Shredline can read (it reads MP3, WAV, FLAC and Ogg Vorbis)";
        return false;
    }
    ma_uint64 total = 0;
    if (ma_decoder_get_length_in_pcm_frames(&dec, &total) == MA_SUCCESS && total > 0) stereo.reserve(size_t(total) * 2 + 4096);
    std::vector<int16_t> chunk(2 * 16384);
    for (;;) {
        ma_uint64 got = 0;
        ma_result r = ma_decoder_read_pcm_frames(&dec, chunk.data(), 16384, &got);
        stereo.insert(stereo.end(), chunk.begin(), chunk.begin() + std::ptrdiff_t(got * 2));
        if (r != MA_SUCCESS || got < 16384) break;
    }
    ma_decoder_uninit(&dec);
    if (stereo.empty()) {
        err = "there's no sound in it";
        return false;
    }
    return true;
}

std::vector<double> RecTimes(const std::vector<double>& starts, std::vector<SyncPoint> points) {
    const int n = int(starts.size());
    std::vector<double> rec(starts);
    if (n == 0) return rec;
    points.erase(std::remove_if(points.begin(), points.end(), [&](const SyncPoint& p) { return p.play < 0 || p.play >= n; }),
                 points.end());
    std::sort(points.begin(), points.end(), [](const SyncPoint& a, const SyncPoint& b) { return a.play < b.play; });
    // One point per play, and each later than the one before.
    std::vector<SyncPoint> pts;
    for (const auto& p : points) {
        if (!pts.empty() && pts.back().play == p.play) pts.back() = p;
        else if (pts.empty() || p.rec > pts.back().rec) pts.push_back(p);
    }
    if (pts.empty()) return rec;
    if (pts.size() == 1) {
        for (int i = 0; i < n; i++) rec[size_t(i)] = pts[0].rec + starts[size_t(i)] - starts[size_t(pts[0].play)];
        return rec;
    }
    // Stretch between each two points; the ends carry on at their nearest.
    auto ratio = [&](size_t a) {
        double ds = starts[size_t(pts[a + 1].play)] - starts[size_t(pts[a].play)];
        return ds > 1e-9 ? (pts[a + 1].rec - pts[a].rec) / ds : 1.0;
    };
    size_t seg = 0;
    for (int i = 0; i < n; i++) {
        while (seg + 2 < pts.size() && i >= pts[seg + 1].play) seg++;
        const SyncPoint& a = pts[seg];
        rec[size_t(i)] = a.rec + (starts[size_t(i)] - starts[size_t(a.play)]) * ratio(seg);
    }
    return rec;
}

void WarpSequence(Sequence& seq, const std::vector<int>& songPlay, const std::vector<double>& rec) {
    if (seq.plays.empty() || rec.size() < 2) return;
    const std::vector<Play> old = seq.plays;
    const int songPlays = int(rec.size()) - 1;
    // Each play's new start and how much it's stretched.
    std::vector<double> start(old.size()), ratio(old.size());
    double at = old[0].sec;
    for (size_t j = 0; j < old.size(); j++) {
        const double was = old[j].endSec - old[j].sec;
        const int sp = j < songPlay.size() ? songPlay[j] : -1;
        double now = sp >= 0 && sp < songPlays ? rec[size_t(sp + 1)] - rec[size_t(sp)] : was;
        if (was > 1e-9) now = std::clamp(now, was * 0.25, was * 4);  // never backwards, nor wildly off
        start[j] = at;
        ratio[j] = was > 1e-9 ? now / was : 1;
        at += was > 1e-9 ? now : 0;
    }
    auto playOf = [&](double t) {
        auto it = std::upper_bound(old.begin(), old.end(), t, [](double v, const Play& p) { return v < p.sec; });
        return it == old.begin() ? size_t(0) : size_t(it - old.begin()) - 1;
    };
    auto warp = [&](double t) {
        size_t j = playOf(t);
        return start[j] + (t - old[j].sec) * ratio[j];
    };
    // The tempo map: a segment wherever the tempo or a play changes.
    std::vector<int> ticks;
    for (const auto& s : seq.tempo) ticks.push_back(s.tick);
    for (const auto& p : old) ticks.push_back(p.tick);
    std::sort(ticks.begin(), ticks.end());
    ticks.erase(std::unique(ticks.begin(), ticks.end()), ticks.end());
    std::vector<Sequence::Segment> tempo;
    for (int t : ticks) {
        const double s = seq.TickToSec(t);
        auto it = std::upper_bound(seq.tempo.begin(), seq.tempo.end(), t, [](int v, const Sequence::Segment& g) { return v < g.tick; });
        const double spt = (it == seq.tempo.begin() ? *it : *(it - 1)).secPerTick;
        tempo.push_back({t, warp(s), spt * ratio[playOf(s)]});
    }
    for (auto& e : seq.events) e.time = warp(e.time);
    for (auto& e : seq.clicks) e.time = warp(e.time);
    for (size_t j = 0; j < old.size(); j++) {
        seq.plays[j].sec = start[j];
        seq.plays[j].endSec = start[j] + (old[j].endSec - old[j].sec) * ratio[j];
    }
    seq.length = warp(seq.length);
    seq.tempo = std::move(tempo);
}

void Tapper::Start(int play, const std::vector<double>& starts, const std::vector<double>& rec) {
    active_ = true;
    first_ = play;
    starts_ = starts;
    rec_ = rec;
    taps_.clear();
}

int Tapper::Tap(double rec) {
    if (!active_ || starts_.size() < 2) return -1;
    const int plays = int(starts_.size()) - 1;
    if (taps_.empty()) {
        if (first_ < 0 || first_ >= plays) return -1;
        taps_.push_back({first_, rec});
        return first_;
    }
    const SyncPoint last = taps_.back();
    if (last.play + 1 >= plays) return -1;  // the song's over
    // How the recording's going against the tab: its last few taps, or
    // the map so far until there are two.
    double ratio = 1;
    if (taps_.size() >= 2) {
        const SyncPoint& a = taps_[taps_.size() >= 5 ? taps_.size() - 5 : 0];
        const double ds = starts_[size_t(last.play)] - starts_[size_t(a.play)];
        if (ds > 1e-9) ratio = (last.rec - a.rec) / ds;
    } else {
        const double ds = starts_[size_t(last.play + 1)] - starts_[size_t(last.play)];
        if (ds > 1e-9 && rec_.size() == starts_.size()) ratio = (rec_[size_t(last.play + 1)] - rec_[size_t(last.play)]) / ds;
    }
    if (!(ratio > 0.2 && ratio < 5)) ratio = 1;
    auto predicted = [&](int n) { return last.rec + (starts_[size_t(last.play + n)] - starts_[size_t(last.play)]) * ratio; };
    const double bar = predicted(1) - last.rec;
    if (rec - last.rec < 0.4 * bar) return -1;  // a double tap
    int best = 1;
    for (int n = 2; n <= 16 && last.play + n < plays; n++)
        if (std::fabs(rec - predicted(n)) < std::fabs(rec - predicted(best))) best = n;
    taps_.push_back({last.play + best, rec});
    return last.play + best;
}

std::vector<SyncPoint> Tapper::Finish() {
    active_ = false;
    std::vector<SyncPoint> out = taps_;
    if (taps_.size() >= 3) {
        for (size_t i = 0; i < taps_.size(); i++) {
            size_t a = i >= 2 ? i - 2 : 0, b = std::min(taps_.size() - 1, i + 2);
            double sx = 0, sy = 0, sxx = 0, sxy = 0;
            const double n = double(b - a + 1), x0 = starts_[size_t(taps_[i].play)];
            for (size_t k = a; k <= b; k++) {
                double x = starts_[size_t(taps_[k].play)] - x0, y = taps_[k].rec;
                sx += x, sy += y, sxx += x * x, sxy += x * y;
            }
            const double d = n * sxx - sx * sx;
            if (std::fabs(d) > 1e-12) out[i].rec = (sy * sxx - sx * sxy) / d;  // the line's value at x = 0
        }
        // Smoothing never puts one before the one before.
        for (size_t i = 1; i < out.size(); i++)
            if (out[i].rec <= out[i - 1].rec) out[i].rec = taps_[i].rec > out[i - 1].rec ? taps_[i].rec : out[i - 1].rec + 0.01;
    }
    taps_.clear();
    return out;
}

void Tapper::Cancel() {
    active_ = false;
    taps_.clear();
}

std::vector<SyncPoint> Merge(std::vector<SyncPoint> points, const std::vector<SyncPoint>& taps) {
    if (taps.empty()) return points;
    int lo = taps.front().play, hi = taps.front().play;
    for (const auto& t : taps) lo = std::min(lo, t.play), hi = std::max(hi, t.play);
    points.erase(std::remove_if(points.begin(), points.end(), [&](const SyncPoint& p) { return p.play >= lo && p.play <= hi; }),
                 points.end());
    points.insert(points.end(), taps.begin(), taps.end());
    std::sort(points.begin(), points.end(), [](const SyncPoint& a, const SyncPoint& b) { return a.play < b.play; });
    return points;
}

}  // namespace fw
