#include "sng.h"

#include <algorithm>
#include <cstring>

#include "gp.h"
#include "psarc.h"
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz/miniz.h"

namespace fw {

const std::array<uint8_t, 32> kSngKeyPc = {0xCB, 0x64, 0x8D, 0xF3, 0xD1, 0x2A, 0x16, 0xBF, 0x71, 0x70, 0x14,
                                           0x14, 0xE6, 0x96, 0x19, 0xEC, 0x17, 0x1C, 0xCA, 0x5D, 0x2A, 0x14,
                                           0x2E, 0x3E, 0x59, 0xDE, 0x7A, 0xDD, 0xA1, 0x8A, 0x3A, 0x30};
const std::array<uint8_t, 32> kSngKeyMac = {0x98, 0x21, 0x33, 0x0E, 0x34, 0xB9, 0x1F, 0x70, 0xD0, 0xA4, 0x8C,
                                            0xBD, 0x62, 0x59, 0x93, 0x12, 0x69, 0x70, 0xCE, 0xA0, 0x91, 0x92,
                                            0xC0, 0xE6, 0xCD, 0xA6, 0x76, 0xCC, 0x98, 0x38, 0x28, 0x9D};

std::vector<uint8_t> CtrCrypt(const std::array<uint8_t, 32>& key, const uint8_t iv[16], const uint8_t* data, size_t n) {
    Aes256 aes(key);
    std::vector<uint8_t> out(n);
    uint8_t ctr[16], ks[16];
    std::memcpy(ctr, iv, 16);
    for (size_t i = 0; i < n; i += 16) {
        aes.EncryptBlock(ctr, ks);
        for (size_t j = 0; j < 16 && i + j < n; j++) out[i + j] = data[i + j] ^ ks[j];
        for (int k = 15; k >= 0 && ++ctr[k] == 0; k--) {
        }
    }
    return out;
}

namespace {

// Reader walks the inflated tables, throwing if they run short.
class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& d) : d_(d) {}
    const uint8_t* take(size_t n) {
        if (n > d_.size() - at_) throw FormatError(".sng: it ends too soon");
        const uint8_t* p = &d_[at_];
        at_ += n;
        return p;
    }
    void skip(size_t n) { take(n); }
    uint32_t u32() {
        const uint8_t* p = take(4);
        return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
    }
    int i32() { return int(int32_t(u32())); }
    int i16() {
        const uint8_t* p = take(2);
        return int16_t(uint16_t(p[0] | p[1] << 8));
    }
    int i8() { return int8_t(*take(1)); }
    float f32() {
        uint32_t u = u32();
        float f;
        std::memcpy(&f, &u, 4);
        return f;
    }
    std::string str(size_t n) {
        const char* p = reinterpret_cast<const char*>(take(n));
        return std::string(p, std::find(p, p + n, '\0'));
    }
    // count reads a table's count, sane for records of at least size bytes.
    size_t count(size_t size) {
        uint32_t n = u32();
        if (size > 0 && n > (d_.size() - at_) / size) throw FormatError(".sng: a table runs past its end");
        return n;
    }
    // skipTable steps over a table of fixed-size records.
    void skipTable(size_t size) { skip(count(size) * size); }

private:
    const std::vector<uint8_t>& d_;
    size_t at_ = 0;
};

std::vector<SngBend> bends(Reader& r, size_t n) {
    std::vector<SngBend> out;
    for (size_t i = 0; i < n; i++) {
        SngBend b;
        b.time = r.f32();
        b.step = r.f32();
        r.skip(4);  // unknowns
        out.push_back(b);
    }
    return out;
}

// Writer is Reader's other half, for MakeSng.
struct Writer {
    std::vector<uint8_t> d;
    void u32(uint32_t v) {
        for (int i = 0; i < 4; i++) d.push_back(uint8_t(v >> (8 * i)));
    }
    void i16(int v) {
        d.push_back(uint8_t(v));
        d.push_back(uint8_t(v >> 8));
    }
    void i8(int v) { d.push_back(uint8_t(v)); }
    void f32(float f) {
        uint32_t u;
        std::memcpy(&u, &f, 4);
        u32(u);
    }
    void str(const std::string& s, size_t n) {
        for (size_t i = 0; i < n; i++) d.push_back(i < s.size() && i + 1 < n ? uint8_t(s[i]) : 0);
    }
    void zeros(size_t n) { d.insert(d.end(), n, 0); }
    void bends(const std::vector<SngBend>& b) {
        for (const auto& x : b) {
            f32(x.time);
            f32(x.step);
            zeros(4);
        }
    }
};

}  // namespace

Sng ParseSng(const std::vector<uint8_t>& plain) {
    Reader r(plain);
    Sng s;
    for (size_t i = 0, n = r.count(16); i < n; i++) {
        SngBeat b;
        b.time = r.f32();
        b.measure = r.i16();
        b.beat = r.i16();
        r.skip(4);  // its phrase iteration
        b.mask = r.u32();
        s.beats.push_back(b);
    }
    for (size_t i = 0, n = r.count(44); i < n; i++) {
        SngPhrase p;
        r.skip(4);  // solo, disparity, ignore, padding
        p.maxDifficulty = r.i32();
        r.skip(4);  // how many times it's played
        p.name = r.str(32);
        s.phrases.push_back(p);
    }
    for (size_t i = 0, n = r.count(72); i < n; i++) {
        SngChord c;
        c.mask = r.u32();
        for (int& f : c.frets) f = r.i8();
        for (int& f : c.fingers) f = r.i8();
        r.skip(24);  // each string's MIDI note
        c.name = r.str(32);
        s.chords.push_back(c);
    }
    // A chord's notes: each string's mask, 32 bends (and how many are
    // used), slides and vibrato.
    for (size_t i = 0, n = r.count(2376); i < n; i++) {
        SngChordNotes c;
        for (auto& m : c.mask) m = r.u32();
        for (auto& b : c.bends) {
            auto all = bends(r, 32);
            size_t used = std::min<size_t>(32, size_t(std::max(0, r.i32())));
            b.assign(all.begin(), all.begin() + long(used));
        }
        for (int& v : c.slideTo) v = r.i8();
        for (int& v : c.slideUnpitchTo) v = r.i8();
        for (int& v : c.vibrato) v = r.i16();
        s.chordNotes.push_back(c);
    }
    // Lyrics, and when there are any the font they're drawn in.
    const size_t lyrics = r.count(60);
    for (size_t i = 0; i < lyrics; i++) {
        SngVocal v;
        v.time = r.f32();
        v.note = r.i32();
        v.length = r.f32();
        v.lyric = r.str(48);
        s.vocals.push_back(v);
    }
    if (lyrics > 0) {
        r.skipTable(32);   // symbol headers
        r.skipTable(144);  // textures
        r.skipTable(44);   // definitions
    }
    for (size_t i = 0, n = r.count(24); i < n; i++) {
        SngPhraseIteration it;
        it.phrase = r.i32();
        it.start = r.f32();
        it.next = r.f32();
        r.skip(12);  // its easy, medium and hard levels
        s.iterations.push_back(it);
    }
    r.skipTable(16);  // phrase extra info by level
    // Linked difficulties: a level break and its phrases.
    for (size_t i = 0, n = r.count(8); i < n; i++) {
        r.skip(4);
        r.skipTable(4);
    }
    r.skipTable(260);  // actions
    r.skipTable(260);  // events
    r.skipTable(8);    // tones
    r.skipTable(8);    // DNA
    for (size_t i = 0, n = r.count(88); i < n; i++) {
        SngSection sec;
        sec.name = r.str(32);
        r.skip(4);  // its number
        sec.start = r.f32();
        sec.end = r.f32();
        r.skip(8 + 36);  // its phrase iterations, which strings it uses
        s.sections.push_back(sec);
    }
    for (size_t i = 0, n = r.count(4); i < n; i++) {
        SngLevel lv;
        lv.difficulty = r.i32();
        r.skipTable(28);  // anchors
        r.skipTable(12);  // anchor extensions
        r.skipTable(20);  // fingerprints: chords held
        r.skipTable(20);  // and arpeggios
        for (size_t k = 0, nn = r.count(67); k < nn; k++) {
            SngNote nt;
            nt.mask = r.u32();
            r.skip(8);  // flags, hash
            nt.time = r.f32();
            nt.string = r.i8();
            nt.fret = r.i8();
            r.skip(2);  // its anchor's fret and width
            nt.chord = r.i32();
            nt.chordNotes = r.i32();
            nt.phrase = r.i32();
            nt.phraseIteration = r.i32();
            r.skip(4 + 6);  // fingerprints, the next, previous and parent notes
            nt.slideTo = r.i8();
            nt.slideUnpitchTo = r.i8();
            nt.leftHand = r.i8();
            r.skip(4);  // tap, pick direction, slap, pluck: the mask has them
            r.skip(2);  // vibrato
            nt.sustain = r.f32();
            nt.maxBend = r.f32();
            nt.bends = bends(r, r.count(12));
            lv.notes.push_back(std::move(nt));
        }
        r.skipTable(4);  // average notes per phrase
        r.skipTable(4);  // notes in each phrase iteration
        r.skipTable(4);  // and again, without ignored ones
        s.levels.push_back(std::move(lv));
    }
    // The metadata: scores, the first beat's length and start, the capo,
    // when it was made, which part, how long, the tuning.
    r.skip(4 * 8 + 4 + 4);
    s.capo = std::max(0, r.i8());
    r.skip(32 + 2);
    s.songLength = r.f32();
    for (size_t i = 0, n = r.count(2); i < n; i++) s.tuning.push_back(r.i16());
    return s;
}

Sng ReadSng(const std::vector<uint8_t>& file, const std::array<uint8_t, 32>& key) {
    if (file.size() < 8 || file[0] != 0x4A || file[1] != 0 || file[2] != 0 || file[3] != 0) throw FormatError(".sng: not one");
    const uint32_t flags = uint32_t(file[4]) | uint32_t(file[5]) << 8 | uint32_t(file[6]) << 16 | uint32_t(file[7]) << 24;
    std::vector<uint8_t> body;
    if (flags & 2) {
        // Encrypted: the IV, then the rest (a signature may follow the
        // zlib stream; inflating stops before it).
        if (file.size() < 24) throw FormatError(".sng: it ends too soon");
        body = CtrCrypt(key, &file[8], &file[24], file.size() - 24);
    } else
        body.assign(file.begin() + 8, file.end());
    if (flags & 1) {
        if (body.size() < 6) throw FormatError(".sng: it ends too soon");
        const uint32_t n = uint32_t(body[0]) | uint32_t(body[1]) << 8 | uint32_t(body[2]) << 16 | uint32_t(body[3]) << 24;
        if (n > 64u << 20) throw FormatError(".sng: too big");
        std::vector<uint8_t> plain(n);
        size_t got = tinfl_decompress_mem_to_mem(plain.data(), plain.size(), &body[4], body.size() - 4, TINFL_FLAG_PARSE_ZLIB_HEADER);
        if (got == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED || got != n) throw FormatError(".sng: can't be inflated (a Mac one, or damaged?)");
        body = std::move(plain);
    }
    return ParseSng(body);
}

std::vector<uint8_t> MakeSng(const Sng& s, const std::array<uint8_t, 32>& key) {
    Writer w;
    w.u32(uint32_t(s.beats.size()));
    for (const auto& b : s.beats) {
        w.f32(b.time);
        w.i16(b.measure);
        w.i16(b.beat);
        w.u32(0);
        w.u32(b.mask);
    }
    w.u32(uint32_t(s.phrases.size()));
    for (const auto& p : s.phrases) {
        w.zeros(4);
        w.u32(uint32_t(p.maxDifficulty));
        w.u32(0);
        w.str(p.name, 32);
    }
    w.u32(uint32_t(s.chords.size()));
    for (const auto& c : s.chords) {
        w.u32(c.mask);
        for (int f : c.frets) w.i8(f);
        for (int f : c.fingers) w.i8(f);
        w.zeros(24);
        w.str(c.name, 32);
    }
    w.u32(uint32_t(s.chordNotes.size()));
    for (const auto& c : s.chordNotes) {
        for (auto m : c.mask) w.u32(m);
        for (const auto& b : c.bends) {
            std::vector<SngBend> all(b.begin(), b.begin() + long(std::min<size_t>(32, b.size())));
            const size_t used = all.size();
            all.resize(32);
            w.bends(all);
            w.u32(uint32_t(used));
        }
        for (int v : c.slideTo) w.i8(v);
        for (int v : c.slideUnpitchTo) w.i8(v);
        for (int v : c.vibrato) w.i16(v);
    }
    w.u32(uint32_t(s.vocals.size()));
    for (const auto& v : s.vocals) {
        w.f32(v.time);
        w.u32(uint32_t(v.note));
        w.f32(v.length);
        w.str(v.lyric, 48);
    }
    if (!s.vocals.empty()) w.u32(0), w.u32(0), w.u32(0);  // the font's tables, empty
    w.u32(uint32_t(s.iterations.size()));
    for (const auto& it : s.iterations) {
        w.u32(uint32_t(it.phrase));
        w.f32(it.start);
        w.f32(it.next);
        w.zeros(12);
    }
    for (int i = 0; i < 6; i++) w.u32(0);  // extra info, linked difficulties, actions, events, tones, DNA
    w.u32(uint32_t(s.sections.size()));
    for (size_t i = 0; i < s.sections.size(); i++) {
        w.str(s.sections[i].name, 32);
        w.u32(uint32_t(i + 1));
        w.f32(s.sections[i].start);
        w.f32(s.sections[i].end);
        w.zeros(8 + 36);
    }
    w.u32(uint32_t(s.levels.size()));
    for (const auto& lv : s.levels) {
        w.u32(uint32_t(lv.difficulty));
        for (int i = 0; i < 4; i++) w.u32(0);  // anchors, extensions, fingerprints
        w.u32(uint32_t(lv.notes.size()));
        for (const auto& n : lv.notes) {
            w.u32(n.mask);
            w.zeros(8);
            w.f32(n.time);
            w.i8(n.string);
            w.i8(n.fret);
            w.zeros(2);
            w.u32(uint32_t(n.chord));
            w.u32(uint32_t(n.chordNotes));
            w.u32(uint32_t(n.phrase));
            w.u32(uint32_t(n.phraseIteration));
            w.zeros(4 + 6);
            w.i8(n.slideTo);
            w.i8(n.slideUnpitchTo);
            w.i8(n.leftHand);
            w.zeros(4 + 2);
            w.f32(n.sustain);
            w.f32(n.maxBend);
            w.u32(uint32_t(n.bends.size()));
            w.bends(n.bends);
        }
        for (int i = 0; i < 3; i++) w.u32(0);
    }
    w.zeros(4 * 8 + 4 + 4);
    w.i8(s.capo > 0 ? s.capo : -1);
    w.zeros(32 + 2);
    w.f32(s.songLength);
    w.u32(uint32_t(s.tuning.size()));
    for (int t : s.tuning) w.i16(t);
    w.zeros(4 + 4 + 4);  // first note times, the most difficult level

    // Compressed (its length first), then encrypted under a zero IV.
    mz_ulong zn = mz_compressBound(mz_ulong(w.d.size()));
    std::vector<uint8_t> body(4 + zn);
    for (int i = 0; i < 4; i++) body[size_t(i)] = uint8_t(w.d.size() >> (8 * i));
    if (mz_compress2(&body[4], &zn, w.d.data(), mz_ulong(w.d.size()), 9) != MZ_OK) throw FormatError(".sng: can't compress");
    body.resize(4 + zn);
    const uint8_t iv[16] = {};
    auto enc = CtrCrypt(key, iv, body.data(), body.size());
    std::vector<uint8_t> out = {0x4A, 0, 0, 0, 3, 0, 0, 0};
    out.insert(out.end(), iv, iv + 16);
    out.insert(out.end(), enc.begin(), enc.end());
    return out;
}

}  // namespace fw
