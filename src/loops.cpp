#include "loops.h"

#include <algorithm>

namespace fw {

namespace {

std::string sectionName(const MasterBar& mb) { return mb.section.empty() ? mb.sectionLetter : mb.section; }

// "bar 5" or "bars 5–8", numbered from one.
std::string barsText(int first, int last) {
    if (first == last) return "bar " + std::to_string(first + 1);
    return "bars " + std::to_string(first + 1) + "\xE2\x80\x93" + std::to_string(last + 1);
}

}  // namespace

std::string ClipLoopName(const std::string& name) {
    size_t a = name.find_first_not_of(" \t"), z = name.find_last_not_of(" \t");
    if (a == std::string::npos) return {};
    std::string out = name.substr(a, z - a + 1);
    if (out.size() > kLoopNameMax) {
        size_t n = kLoopNameMax;
        // Not through a UTF-8 character: back to where one starts.
        while (n > 0 && (static_cast<unsigned char>(out[n]) & 0xC0) == 0x80) n--;
        out.resize(n);
    }
    return out;
}

int BarAtTick(const Score& s, int tick) {
    const auto& mbs = s.masterBars;
    auto it = std::upper_bound(mbs.begin(), mbs.end(), tick, [](int t, const MasterBar& m) { return t < m.start; });
    return std::max(0, int(it - mbs.begin()) - 1);
}

void LoopBars(const Score& s, int from, int to, int& first, int& last) {
    first = BarAtTick(s, from);
    last = std::max(first, BarAtTick(s, std::max(from, to - 1)));
}

bool SectionBars(const Score& s, int bar, int& first, int& last, std::string* name) {
    const int bars = s.Bars();
    bool any = false;
    first = 0;
    last = bars - 1;
    if (name) name->clear();
    for (int b = 0; b < bars; b++) {
        const MasterBar& mb = s.masterBars[size_t(b)];
        if (!mb.hasSection) continue;
        any = true;
        if (b <= bar) {
            first = b;
            if (name) *name = sectionName(mb);
        } else {
            last = b - 1;
            break;
        }
    }
    return any;
}

std::string LoopName(const Score& s, int from, int to) {
    if (s.masterBars.empty()) return "Loop";
    int first = 0, last = 0;
    LoopBars(s, from, to, first, last);
    std::string bars = barsText(first, last);
    int aFirst = 0, aLast = 0, bFirst = 0, bLast = 0;
    std::string a, b;
    bool any = SectionBars(s, first, aFirst, aLast, &a);
    SectionBars(s, last, bFirst, bLast, &b);
    // The sections it runs from and to; one with no name doesn't count.
    std::string name = a;
    if (bFirst != aFirst && !b.empty()) name = a.empty() ? b : a + " \xE2\x80\x93 " + b;
    if (!any || name.empty()) {
        bars[0] = 'B';
        return bars;
    }
    // Whole sections need no bar numbers.
    const MasterBar& lastBar = s.masterBars[size_t(last)];
    bool whole = !a.empty() && first == aFirst && last == bLast && from <= s.masterBars[size_t(first)].start &&
                 to >= lastBar.start + lastBar.Duration();
    return whole ? name : name + ", " + bars;
}

int FindLoop(const std::vector<SavedLoop>& loops, int from, int to) {
    for (size_t i = 0; i < loops.size(); i++)
        if (loops[i].from == from && loops[i].to == to) return int(i);
    return -1;
}

void FitLoops(const Score& s, std::vector<SavedLoop>& loops) {
    int total = s.masterBars.empty() ? 0 : s.masterBars.back().start + s.masterBars.back().Duration();
    loops.erase(std::remove_if(loops.begin(), loops.end(), [&](const SavedLoop& l) { return l.from < 0 || l.to <= l.from || l.to > total; }), loops.end());
}

}  // namespace fw
