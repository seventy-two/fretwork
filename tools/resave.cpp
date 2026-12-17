// resave reads a Guitar Pro file and saves it as .gp, as Shredline does,
// for round-trip tests:
//
//   resave [--regenerate] <in> <out.gp>
//
// --regenerate treats every beat and note as edited, so they're all
// written from the model rather than copied from the original.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

#include "gp.h"
#include "gpwrite.h"

int main(int argc, char** argv) {
    bool regenerate = argc > 1 && std::strcmp(argv[1], "--regenerate") == 0;
    int a = regenerate ? 2 : 1;
    if (argc - a != 2) {
        std::fprintf(stderr, "usage: resave [--regenerate] <in> <out.gp>\n");
        return 2;
    }
    std::ifstream in(argv[a], std::ios::binary);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    try {
        fw::Score s = fw::LoadScore(data);
        if (regenerate && s.source) {
            auto src = std::make_shared<fw::Source>(*s.source);
            src->original.reset();
            s.source = src;
        }
        auto out = fw::WriteGp(s, &data);
        std::ofstream(argv[a + 1], std::ios::binary).write(reinterpret_cast<const char*>(out.data()), long(out.size()));
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s: %s\n", argv[a], e.what());
        return 1;
    }
}
