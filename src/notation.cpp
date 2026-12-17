#include "notation.h"

#include <algorithm>
#include <cstdlib>

namespace fw {
namespace {

// The order sharps and flats are added to a key, by letter.
constexpr int kSharpOrder[7] = {3, 0, 4, 1, 5, 2, 6};  // F C G D A E B
constexpr int kFlatOrder[7] = {6, 2, 5, 1, 4, 0, 3};   // B E A D G C F
constexpr int kNatural[7] = {0, 2, 4, 5, 7, 9, 11};    // C D E F G A B

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

}  // namespace

int KeyAlter(int key, int step) {
    for (int i = 0; i < std::min(7, std::abs(key)); i++) {
        if (key > 0 && kSharpOrder[i] == step) return 1;
        if (key < 0 && kFlatOrder[i] == step) return -1;
    }
    return 0;
}

Spelling Spell(int pitch, int key, int prefer) {
    int pc = ((pitch % 12) + 12) % 12;
    Spelling best;
    bool found = false;
    // In the key: the letter whose key alteration lands on this pitch.
    for (int step = 0; step < 7 && !found; step++) {
        int alter = KeyAlter(key, step);
        if (((kNatural[step] + alter) % 12 + 12) % 12 == pc) {
            best.step = step;
            best.alter = alter;
            found = true;
        }
    }
    if (!found) {
        // Out of the key: a natural if one fits, else a sharp or flat as
        // the file or the key leans.
        int lean = prefer != 0 ? prefer : key < 0 ? -1 : 1;
        for (int step = 0; step < 7 && !found; step++)
            if (kNatural[step] == pc) {
                best.step = step;
                best.alter = 0;
                found = true;
            }
        if (!found) {
            for (int step = 0; step < 7 && !found; step++) {
                int want = ((kNatural[step] + lean) % 12 + 12) % 12;
                if (want == pc) {
                    best.step = step;
                    best.alter = lean;
                    found = true;
                }
            }
        }
    }
    // The octave of the letter (B# and Cb cross the octave line).
    int naturalPitch = pitch - best.alter;
    best.octave = floorDiv(naturalPitch, 12) - 1;
    return best;
}

int StaffLine(const Spelling& s, Clef clef) {
    // Bottom lines: E4 (treble), G2 (bass); neutral (drums) as treble.
    int bottom = clef == Clef::Bass ? 4 * 7 + 4 - 2 * 7 : 4 * 7 + 2;
    return s.Diatonic() - bottom;
}

std::vector<int> KeyAccidentalLines(int key, Clef clef) {
    // Positions in treble clef: sharps F5 C5 G5 D5 A4 E5 B4; flats B4 E5 A4 D5 G4 C5 F4.
    static const int sharps[7] = {8, 5, 9, 6, 3, 7, 4};
    static const int flats[7] = {4, 7, 3, 6, 2, 5, 1};
    std::vector<int> out;
    int shift = clef == Clef::Bass ? -2 : 0;
    for (int i = 0; i < std::min(7, std::abs(key)); i++) out.push_back((key > 0 ? sharps[i] : flats[i]) + shift);
    return out;
}

int BarAccidentals::Show(const Spelling& s) {
    int d = s.Diatonic();
    auto it = set_.find(d);
    int current = it != set_.end() ? it->second : KeyAlter(key_, s.step);
    if (current == s.alter) return kNone;
    set_[d] = s.alter;
    return s.alter;
}

int WrittenPitch(const Staff& st, int sounding) { return sounding - st.transpose; }

Clef DefaultClef(const Staff& st) {
    if (st.percussion) return Clef::Neutral;
    if (st.tuning.empty()) return Clef::Treble;
    int lowest = *std::min_element(st.tuning.begin(), st.tuning.end());
    return WrittenPitch(st, lowest) < 43 ? Clef::Bass : Clef::Treble;  // below G2 written
}

}  // namespace fw
