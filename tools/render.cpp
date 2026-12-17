// render plays a score (or bars of it) into a WAV, to listen to the synth
// offline:
//   render <soundfont.sf2> <file.gp5> <out.wav> [firstBar lastBar] [solo track]
// Bars count from 1. A Rocksmith song's recording plays along when
// SHREDLINE_WEM_CODEBOOKS names Wwise's codebook library; RENDER_SPEED
// plays at a speed (0.5 for half).
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

#include "gp.h"
#include "player.h"
#include "wem.h"

static std::vector<uint8_t> readFile(const char* p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    auto sf2 = readFile(argv[1]);
    fw::Score s = fw::LoadScore(readFile(argv[2]));
    fw::Sequence seq = fw::BuildSequence(s);
    double from = 0, to = seq.length;
    if (argc > 5) {
        int a = std::atoi(argv[4]) - 1, b = std::atoi(argv[5]) - 1;
        int pa = seq.FirstPlayOf(a), pb = seq.FirstPlayOf(b, pa);
        if (pa >= 0 && pb >= 0) {
            from = seq.plays[size_t(pa)].sec;
            to = seq.plays[size_t(pb)].endSec;
        }
    }
    fw::Player p;
    if (!p.OpenOffline(sf2.data(), sf2.size())) return 1;
    p.Load(seq);
    if (argc > 6) {
        fw::Mix m;
        m.solo = true;
        p.SetMix(std::atoi(argv[6]), m);
    }
    const char* books = std::getenv("SHREDLINE_WEM_CODEBOOKS");
    if (books && s.recording && !s.recording->wem.empty()) {
        fw::WemAudio a;
        std::string err;
        if (!fw::DecodeWem(s.recording->wem, readFile(books), a, err) || a.channels != 2) {
            std::fprintf(stderr, "recording: %s\n", err.c_str());
            return 1;
        }
        auto pcm = std::make_shared<const std::vector<int16_t>>(fw::Resample(a.pcm, a.rate, fw::Player::kRate));
        p.SetRecording(pcm, fw::Player::kRate, s.recording->offset);
    }
    if (const char* sp = std::getenv("RENDER_SPEED")) p.SetSpeed(std::atof(sp));
    p.SetRange(from, to, false);
    p.Seek(from);
    p.Play();
    std::vector<float> out, buf(2 * 512);
    while (p.Playing() && out.size() < size_t(fw::Player::kRate) * 2 * 900) {
        p.Render(buf.data(), 512);
        out.insert(out.end(), buf.begin(), buf.end());
    }
    FILE* f = fopen(argv[3], "wb");
    auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    uint32_t bytes = uint32_t(out.size() * 2);
    fwrite("RIFF", 1, 4, f); u32(36 + bytes); fwrite("WAVEfmt ", 1, 8, f); u32(16); u16(1); u16(2);
    u32(fw::Player::kRate); u32(fw::Player::kRate * 4); u16(4); u16(16); fwrite("data", 1, 4, f); u32(bytes);
    for (float x : out) {
        int v = int(x * 32767);
        u16(uint16_t(int16_t(v > 32767 ? 32767 : v < -32768 ? -32768 : v)));
    }
    fclose(f);
    std::printf("%.1fs of audio, song %.1fs, %zu plays of %d bars\n", out.size() / 2.0 / fw::Player::kRate, seq.length,
                seq.plays.size(), s.Bars());
}
