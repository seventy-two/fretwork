// dump prints a score in a plain line format that tools/ref/dump.mjs also
// writes from alphaTab, so the readers can be compared file by file:
//   dump <file>...
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "gp.h"
#include "playorder.h"

using namespace fw;

static std::vector<uint8_t> readFile(const char* p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

static void dump(const Score& s) {
    std::printf("S %s|%s\n", s.title.c_str(), s.artist.c_str());
    std::printf("P");
    for (const auto& p : PlayOrder(s)) std::printf(" %d", p.bar);
    std::printf("\n");
    for (const auto& mb : s.masterBars) {
        std::vector<int> dirs;
        for (auto d : mb.directions) dirs.push_back(int(d));
        std::sort(dirs.begin(), dirs.end());
        std::printf("M %d %d/%d rs%d rc%d ae%d ks%d%s tf%d", mb.index, mb.numerator, mb.denominator, mb.repeatStart,
                    mb.repeatCount, mb.alternateEndings, mb.keySignature, mb.minor ? "m" : "", int(mb.tripletFeel));
        for (int d : dirs) std::printf(" d%d", d);
        std::printf("\n");
    }
    for (const auto& t : s.tracks) {
        std::string name = t.name;
        while (!name.empty() && name.back() == ' ') name.pop_back();
        std::printf("T %d %s st%zu", t.index, name.c_str(), t.staves.size());
        // A drum staff's tuning means nothing (files hold none, or zeros).
        if (!t.Main().percussion)
            for (int p : t.Main().tuning) std::printf(" %d", p);
        std::printf(" capo%d\n", t.Main().capo);
        for (size_t si = 0; si < t.staves.size(); si++) {
            const Staff& st = t.staves[si];
            for (size_t b = 0; b < st.bars.size(); b++) {
                for (size_t v = 0; v < st.bars[b].voices.size(); v++) {
                    const auto& beats = st.bars[b].voices[v].beats;
                    bool allEmpty = true;
                    for (auto& bt : beats) allEmpty &= bt.empty;
                    if (allEmpty) continue;
                    std::printf("B %d %zu %zu %zu:", t.index, si, b, v);
                    for (const auto& bt : beats) {
                        if (bt.grace != Grace::None) std::printf(" g");
                        else std::printf(" %d", bt.duration);
                        if (bt.grace == Grace::None && bt.dots) std::printf(".%d", bt.dots);
                        if (bt.grace == Grace::None && bt.tupletNumerator != bt.tupletDenominator && bt.tupletNumerator > 0)
                            std::printf("t%d/%d", bt.tupletNumerator, bt.tupletDenominator);
                        if (bt.empty) std::printf("e");
                        std::vector<std::string> ns;
                        for (const auto& n : bt.notes) {
                            char buf[64];
                            if (st.percussion) std::snprintf(buf, sizeof buf, "d");
                            else
                                std::snprintf(buf, sizeof buf, "%d:%d%s%s%s%s", n.string, n.fret, n.tieDestination ? "t" : "",
                                              n.dead ? "x" : "", n.hammerPullOrigin ? "h" : "", n.HasBend() ? "b" : "");
                            ns.push_back(buf);
                        }
                        std::sort(ns.begin(), ns.end());
                        std::printf("[");
                        for (size_t i = 0; i < ns.size(); i++) std::printf("%s%s", i ? "," : "", ns[i].c_str());
                        std::printf("]");
                    }
                    std::printf("\n");
                }
            }
        }
    }
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        std::printf("F %s\n", argv[i]);
        try {
            dump(LoadScore(readFile(argv[i])));
        } catch (const std::exception& e) {
            std::printf("E %s\n", e.what());
        }
    }
}
