// wem2wav decodes a Wwise Vorbis file (a Rocksmith 2014 song's audio) to
// a 16-bit WAV, to check the decoder by ear or against another:
//   wem2wav <packed_codebooks_aoTuV_603.bin> <in.wem> <out.wav>
// An output name ending .ogg gets the rebuilt Ogg Vorbis stream instead.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

#include "wem.h"

static std::vector<uint8_t> readFile(const char* p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

static void put32(std::ofstream& f, uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); }
static void put16(std::ofstream& f, uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); }

static bool endsWith(const std::string& s, const char* tail) {
    size_t n = std::strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: wem2wav <codebooks.bin> <in.wem> <out.wav|out.ogg>\n");
        return 2;
    }
    const auto codebooks = readFile(argv[1]), wem = readFile(argv[2]);
    std::string err;
    std::ofstream out(argv[3], std::ios::binary);

    if (endsWith(argv[3], ".ogg")) {
        std::vector<uint8_t> ogg;
        uint64_t frames = 0;
        if (!fw::WemToOgg(wem, codebooks, ogg, err, &frames)) {
            std::fprintf(stderr, "%s: %s\n", argv[2], err.c_str());
            return 1;
        }
        out.write(reinterpret_cast<const char*>(ogg.data()), std::streamsize(ogg.size()));
        std::printf("%llu frames, %zu bytes of Ogg\n", static_cast<unsigned long long>(frames), ogg.size());
        return 0;
    }

    fw::WemAudio audio;
    const auto t0 = std::chrono::steady_clock::now();
    if (!fw::DecodeWem(wem, codebooks, audio, err)) {
        std::fprintf(stderr, "%s: %s\n", argv[2], err.c_str());
        return 1;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%d channels, %d Hz, %zu frames (%.3f s), decoded in %.0f ms\n", audio.channels, audio.rate, audio.Frames(),
                double(audio.Frames()) / audio.rate, ms);

    // The WAV: little-endian 16-bit PCM (as this machine's memory has it).
    const uint32_t bytes = uint32_t(audio.pcm.size() * 2);
    out.write("RIFF", 4);
    put32(out, 36 + bytes);
    out.write("WAVEfmt ", 8);
    put32(out, 16);
    put16(out, 1);
    put16(out, uint16_t(audio.channels));
    put32(out, uint32_t(audio.rate));
    put32(out, uint32_t(audio.rate * audio.channels * 2));
    put16(out, uint16_t(audio.channels * 2));
    put16(out, 16);
    out.write("data", 4);
    put32(out, bytes);
    out.write(reinterpret_cast<const char*>(audio.pcm.data()), std::streamsize(bytes));
    return out ? 0 : 1;
}
