// Tests for the Wwise Vorbis decoder: its bit packing, Ogg pages, the
// codebook library, the header, and a whole decode of a small stream made
// here (silence, since making sound takes a Vorbis encoder). A real file
// is checked too when SHREDLINE_TEST_WEM names one; none is in the repo.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "tests.h"
#include "wem.h"

using namespace fw;
using wem::BitReader;
using wem::BitWriter;

namespace {

using Bytes = std::vector<uint8_t>;

void testBits() {
    BitWriter w;
    w.Put(1, 1);
    w.Put(2, 2);       // 10, low bit first
    w.Put(0xab, 8);    // straddles two bytes
    w.Put(0, 0);       // nothing
    w.Put(0x12345, 20);
    w.Put(0xdeadbeef, 32);
    w.Put(0xff, 3);    // only the low three bits count
    CHECK_EQ(w.Bits(), size_t(66));
    CHECK_EQ(w.Bytes().size(), size_t(9));
    if (w.Bytes().size() == 9) {
        CHECK_EQ(int(w.Bytes()[0]), 0x5d);  // 1, then 10, then the low five bits of ab (01011): 0101 1101
        CHECK_EQ(int(w.Bytes()[1]), 0x2d);  // the high three of ab (101), the low five of 12345 (00101)
        CHECK_EQ(int(w.Bytes()[8]), 0x03);  // padded with zeros
    }

    BitReader r(w.Bytes().data(), w.Bytes().size());
    CHECK_EQ(r.Get(1), 1u);
    CHECK_EQ(r.Get(2), 2u);
    CHECK_EQ(r.Get(8), 0xabu);
    CHECK_EQ(r.Get(0), 0u);
    CHECK_EQ(r.Get(20), 0x12345u);
    CHECK_EQ(r.Get(32), 0xdeadbeefu);
    CHECK_EQ(r.Get(3), 7u);
    CHECK_EQ(r.Pos(), size_t(66));
    CHECK(!r.Failed());
    CHECK_EQ(r.Get(6), 0u);  // the padding
    CHECK(!r.Failed());
    CHECK_EQ(r.Get(4), 0u);  // past the end
    CHECK(r.Failed());
    CHECK_EQ(r.Pos(), size_t(72));

    // Whole bytes, on a byte boundary and off one.
    BitWriter a, b;
    a.PutBytes("\x01\x80\xff", 3);
    CHECK(a.Bytes() == Bytes({0x01, 0x80, 0xff}));
    b.Put(1, 3);
    b.PutBytes("\x01\x80\xff", 3);
    b.Put(0x15, 5);
    CHECK_EQ(b.Bits(), size_t(32));
    BitReader rb(b.Bytes().data(), b.Bytes().size());
    CHECK_EQ(rb.Get(3), 1u);
    CHECK_EQ(rb.Get(8), 0x01u);
    CHECK_EQ(rb.Get(8), 0x80u);
    CHECK_EQ(rb.Get(8), 0xffu);
    CHECK_EQ(rb.Get(5), 0x15u);
}

// An Ogg page, as read back.
struct Page {
    int flags = 0;
    uint64_t granule = 0;
    uint32_t serial = 0, seq = 0;
    bool crcOk = false;
};

// readOgg splits a stream into its pages and packets; false if it's malformed.
bool readOgg(const Bytes& ogg, std::vector<Page>& pages, std::vector<Bytes>& packets) {
    Bytes cur;
    bool open = false;  // a packet carries on from the last page
    for (size_t at = 0; at < ogg.size();) {
        if (at + 27 > ogg.size() || std::memcmp(&ogg[at], "OggS", 4) || ogg[at + 4] != 0) return false;
        const size_t segs = ogg[at + 26];
        if (at + 27 + segs > ogg.size()) return false;
        size_t body = 0;
        for (size_t i = 0; i < segs; i++) body += ogg[at + 27 + i];
        const size_t size = 27 + segs + body;
        if (at + size > ogg.size()) return false;

        Page p;
        p.flags = ogg[at + 5];
        for (int i = 0; i < 8; i++) p.granule |= uint64_t(ogg[at + 6 + size_t(i)]) << (8 * i);
        for (int i = 0; i < 4; i++) p.serial |= uint32_t(ogg[at + 14 + size_t(i)]) << (8 * i);
        for (int i = 0; i < 4; i++) p.seq |= uint32_t(ogg[at + 18 + size_t(i)]) << (8 * i);
        uint32_t crc = 0;
        for (int i = 0; i < 4; i++) crc |= uint32_t(ogg[at + 22 + size_t(i)]) << (8 * i);
        Bytes copy(ogg.begin() + long(at), ogg.begin() + long(at + size));
        copy[22] = copy[23] = copy[24] = copy[25] = 0;
        p.crcOk = wem::OggCrc(copy.data(), copy.size()) == crc;
        if (bool(p.flags & 1) != open) return false;  // "continued" must match
        pages.push_back(p);

        size_t from = at + 27 + segs;
        for (size_t i = 0; i < segs; i++) {
            const size_t len = ogg[at + 27 + i];
            cur.insert(cur.end(), ogg.begin() + long(from), ogg.begin() + long(from + len));
            from += len;
            open = len == 255;
            if (!open) {
                packets.push_back(cur);
                cur.clear();
            }
        }
        at += size;
    }
    return !open;
}

Bytes pattern(size_t n, int seed) {
    Bytes b(n);
    for (size_t i = 0; i < n; i++) b[i] = uint8_t(i * 7 + size_t(seed) + (i >> 8));
    return b;
}

void testOgg() {
    // The check value of CRC-32/CKSUM without its final inversion.
    CHECK_EQ(wem::OggCrc(reinterpret_cast<const uint8_t*>("123456789"), 9), 0x89a1897fu);
    CHECK_EQ(wem::OggCrc(nullptr, 0), 0u);

    const std::vector<Bytes> in = {
        pattern(30, 1),     // alone on the first page
        pattern(600, 2),    // segments of 255, 255 and 90
        pattern(255, 3),    // ends with an empty segment
        pattern(0, 4),      // an empty packet is one empty segment
        pattern(70000, 5),  // more than a page can hold: 65025 bytes, then the rest
        pattern(5000, 6),
        pattern(10, 7),     // the page before is full, so this starts another
    };
    Bytes ogg;
    wem::OggWriter w(ogg, 0x1234);
    w.Packet(in[0].data(), in[0].size(), 0);
    w.Flush();
    for (size_t i = 1; i < in.size(); i++) w.Packet(in[i].data(), in[i].size(), 1000 * i);
    w.Finish();

    std::vector<Page> pages;
    std::vector<Bytes> out;
    CHECK(readOgg(ogg, pages, out));
    CHECK(out == in);
    CHECK_EQ(pages.size(), size_t(5));
    if (pages.size() == 5) {
        for (size_t i = 0; i < pages.size(); i++) {
            CHECK(pages[i].crcOk);
            CHECK_EQ(pages[i].seq, uint32_t(i));
            CHECK_EQ(pages[i].serial, 0x1234u);
        }
        CHECK_EQ(pages[0].flags, 2);  // the start of the stream
        CHECK_EQ(pages[0].granule, uint64_t(0));
        // Page 1 holds the 600, the 255, the empty one and 249 segments of
        // the 70000: 255 segments, with no room for the rest.
        CHECK_EQ(pages[1].flags, 0);
        CHECK_EQ(pages[1].granule, uint64_t(3000));  // the empty packet is the last to end here
        // Page 2 is the rest of the big packet, page 3 the 5000.
        CHECK_EQ(pages[2].flags, 1);  // carries a packet on
        CHECK_EQ(pages[2].granule, uint64_t(4000));
        CHECK_EQ(pages[3].flags, 0);
        CHECK_EQ(pages[3].granule, uint64_t(5000));
        CHECK_EQ(pages[4].flags, 4);  // the end of the stream
        CHECK_EQ(pages[4].granule, uint64_t(6000));
    }

    // A packet bigger than two pages leaves one with no packet ending in
    // it: its position is all ones.
    Bytes big;
    wem::OggWriter wb(big);
    const Bytes huge = pattern(140000, 8);
    wb.Packet(huge.data(), huge.size(), 77);
    wb.Finish();
    pages.clear();
    out.clear();
    CHECK(readOgg(big, pages, out));
    CHECK_EQ(pages.size(), size_t(3));
    if (pages.size() == 3) {
        CHECK_EQ(pages[0].flags, 2);
        CHECK_EQ(pages[0].granule, ~uint64_t(0));
        CHECK_EQ(pages[1].flags, 1);
        CHECK_EQ(pages[1].granule, ~uint64_t(0));
        CHECK_EQ(pages[2].flags, 1 | 4);
        CHECK_EQ(pages[2].granule, uint64_t(77));
        CHECK(pages[0].crcOk && pages[1].crcOk && pages[2].crcOk);
    }
    CHECK(out.size() == 1 && out[0] == huge);
}

// The library's cut-down codebooks, made here bit by bit.

// plainBook has 1 dimension and `entries` entries, each of length 1 (kept
// in lengthBits bits) and no values: 4 bytes for 2 entries.
Bytes plainBook(uint32_t entries = 2, int lengthBits = 1) {
    BitWriter w;
    w.Put(1, 4);
    w.Put(entries, 14);
    w.Put(0, 1);  // lengths one by one
    w.Put(uint32_t(lengthBits), 3);
    w.Put(0, 1);  // every entry used
    for (uint32_t i = 0; i < entries; i++) w.Put(0, lengthBits);  // length − 1
    w.Put(0, 1);  // no values
    Bytes b = w.Bytes();
    if (w.Bits() % 8 == 0) b.push_back(0);  // the library's extra byte
    return b;
}

// sparseBook has 2 dimensions, 4 entries of which the third is unused,
// and a table of values.
Bytes sparseBook() {
    BitWriter w;
    w.Put(2, 4);
    w.Put(4, 14);
    w.Put(0, 1);
    w.Put(2, 3);  // lengths take 2 bits
    w.Put(1, 1);  // some entries unused
    const int lengths[4] = {2, 2, 0, 1};
    for (int len : lengths) {
        w.Put(len ? 1 : 0, 1);
        if (len) w.Put(uint32_t(len - 1), 2);
    }
    w.Put(1, 1);  // values, type 1
    w.Put(0x11223344, 32);
    w.Put(0x55667788, 32);
    w.Put(3, 4);  // 4 bits each
    w.Put(0, 1);
    w.Put(0x9, 4);  // two per dimension: 2² ≤ 4 < 3²
    w.Put(0x6, 4);
    Bytes b = w.Bytes();
    if (w.Bits() % 8 == 0) b.push_back(0);
    return b;
}

// orderedBook has 5 entries with lengths in order: two of length 2, three of length 3.
Bytes orderedBook() {
    BitWriter w;
    w.Put(1, 4);
    w.Put(5, 14);
    w.Put(1, 1);
    w.Put(1, 5);  // first length − 1
    w.Put(2, 3);  // two of them; 5 left to place takes 3 bits
    w.Put(3, 2);  // three of the next; 3 left takes 2 bits
    w.Put(0, 1);
    Bytes b = w.Bytes();
    if (w.Bits() % 8 == 0) b.push_back(0);
    return b;
}

Bytes library(const std::vector<Bytes>& books) {
    Bytes lib;
    std::vector<uint32_t> offsets;
    for (const auto& b : books) {
        offsets.push_back(uint32_t(lib.size()));
        lib.insert(lib.end(), b.begin(), b.end());
    }
    offsets.push_back(uint32_t(lib.size()));
    for (uint32_t o : offsets)
        for (int i = 0; i < 4; i++) lib.push_back(uint8_t(o >> (8 * i)));
    return lib;
}

void testCodebooks() {
    const Bytes plain = plainBook(), sparse = sparseBook(), ordered = orderedBook();
    CHECK_EQ(plain.size(), size_t(4));
    const Bytes lib = library({plain, sparse, ordered});
    const uint8_t* p = nullptr;
    size_t n = 0;
    CHECK(wem::FindCodebook(lib, 0, p, n));
    CHECK(p == lib.data() && n == plain.size());
    CHECK(wem::FindCodebook(lib, 2, p, n));
    CHECK(p == lib.data() + plain.size() + sparse.size() && n == ordered.size());
    CHECK(!wem::FindCodebook(lib, 3, p, n));
    CHECK(!wem::FindCodebook(lib, 0x3ff, p, n));
    CHECK(!wem::FindCodebook(Bytes(), 0, p, n));
    CHECK(!wem::FindCodebook(Bytes(6, 0xff), 0, p, n));
    CHECK(!wem::FindCodebook(Bytes(64, 0xff), 0, p, n));  // a table offset far outside

    std::string err;
    {
        BitWriter out, want;
        CHECK(wem::RebuildCodebook(plain.data(), plain.size(), out, err));
        want.Put(0x564342, 24);
        want.Put(1, 16);
        want.Put(2, 24);
        want.Put(0, 1);  // not ordered
        want.Put(0, 1);  // not sparse
        want.Put(0, 5);
        want.Put(0, 5);
        want.Put(0, 4);  // no values
        CHECK_EQ(out.Bits(), want.Bits());
        CHECK(out.Bytes() == want.Bytes());
        CHECK_EQ(int(out.Bytes()[0]), 'B');
    }
    {
        BitWriter out, want;
        CHECK(wem::RebuildCodebook(sparse.data(), sparse.size(), out, err));
        want.Put(0x564342, 24);
        want.Put(2, 16);
        want.Put(4, 24);
        want.Put(0, 1);
        want.Put(1, 1);  // sparse
        want.Put(1, 1);
        want.Put(1, 5);
        want.Put(1, 1);
        want.Put(1, 5);
        want.Put(0, 1);  // unused
        want.Put(1, 1);
        want.Put(0, 5);
        want.Put(1, 4);  // values, type 1
        want.Put(0x11223344, 32);
        want.Put(0x55667788, 32);
        want.Put(3, 4);
        want.Put(0, 1);
        want.Put(0x9, 4);
        want.Put(0x6, 4);
        CHECK_EQ(out.Bits(), want.Bits());
        CHECK(out.Bytes() == want.Bytes());
    }
    {
        BitWriter out, want;
        CHECK(wem::RebuildCodebook(ordered.data(), ordered.size(), out, err));
        want.Put(0x564342, 24);
        want.Put(1, 16);
        want.Put(5, 24);
        want.Put(1, 1);
        want.Put(1, 5);
        want.Put(2, 3);
        want.Put(3, 2);
        want.Put(0, 4);
        CHECK_EQ(out.Bits(), want.Bits());
        CHECK(out.Bytes() == want.Bytes());
    }
    {
        // 8 entries make the cut-down book exactly 4 bytes: the library
        // then has a fifth, and without it the size is wrong.
        const Bytes even = plainBook(8);
        CHECK_EQ(even.size(), size_t(5));
        BitWriter out, out2, out3, out4;
        CHECK(wem::RebuildCodebook(even.data(), 5, out, err));
        err.clear();
        CHECK(!wem::RebuildCodebook(even.data(), 4, out2, err));
        CHECK(!err.empty());
        CHECK(!wem::RebuildCodebook(plain.data(), 2, out3, err));  // cut short
        const Bytes bad = plainBook(2, 6);  // lengths can't take 6 bits
        CHECK(!wem::RebuildCodebook(bad.data(), bad.size(), out4, err));
    }
    {
        // Junk never hangs or reads outside itself.
        for (int seed = 0; seed < 64; seed++) {
            const Bytes junk = pattern(size_t(1 + seed * 3), seed * 37);
            BitWriter out;
            wem::RebuildCodebook(junk.data(), junk.size(), out, err);
        }
        CHECK(true);
    }
}

// A .wem made here: one codebook (number `book` in the library), one floor,
// one residue, one mapping and three modes, of which the second has long
// blocks; blocks of 256 and 2048 samples. Packets are given as Wwise has
// them. Zero bits after the mode number say "no sound in any channel", so
// a packet that is just its mode number is silence.
struct Spec {
    std::vector<Bytes> packets;
    uint32_t frames = 0;
    bool bigEndian = false;
    int channels = 2;
    uint32_t book = 0;
    int blockExp0 = 8, blockExp1 = 11;
    uint16_t codec = 0xffff;
    bool vorbChunk = false;  // the header's second half as a chunk of its own
    size_t vorbSize = 0x2a;
};

void put16(Bytes& b, uint32_t v, bool be) {
    if (be) {
        b.push_back(uint8_t(v >> 8));
        b.push_back(uint8_t(v));
    } else {
        b.push_back(uint8_t(v));
        b.push_back(uint8_t(v >> 8));
    }
}

void put32(Bytes& b, uint32_t v, bool be) {
    if (be) {
        put16(b, v >> 16, true);
        put16(b, v & 0xffff, true);
    } else {
        put16(b, v & 0xffff, false);
        put16(b, v >> 16, false);
    }
}

void putTag(Bytes& b, const char* tag) { b.insert(b.end(), tag, tag + 4); }

Bytes setupPacket(uint32_t book) {
    BitWriter w;
    w.Put(0, 8);      // one codebook
    w.Put(book, 10);  // its number in the library
    w.Put(0, 6);      // one floor:
    w.Put(1, 5);      //   one partition
    w.Put(0, 4);      //   of class 0,
    w.Put(0, 3);      //   which has 1 dimension,
    w.Put(0, 2);      //   no subclasses
    w.Put(1, 8);      //   and codebook 0 (stored plus one)
    w.Put(0, 2);      //   multiplier 1
    w.Put(8, 4);      //   x values of 8 bits
    w.Put(128, 8);    //   one point, at 128
    w.Put(0, 6);      // one residue:
    w.Put(0, 2);      //   type 0
    w.Put(0, 24);     //   from 0
    w.Put(0, 24);     //   to 0
    w.Put(0, 24);     //   in partitions of 1
    w.Put(0, 6);      //   one classification
    w.Put(0, 8);      //   class codebook 0
    w.Put(0, 3);      //   no books for any pass
    w.Put(0, 1);
    w.Put(0, 6);      // one mapping:
    w.Put(0, 1);      //   one submap
    w.Put(0, 1);      //   no coupled channels
    w.Put(0, 2);      //   reserved
    w.Put(0, 8);      //   unused
    w.Put(0, 8);      //   floor 0
    w.Put(0, 8);      //   residue 0
    w.Put(2, 6);      // three modes:
    w.Put(0, 1);      //   0: short blocks
    w.Put(0, 8);
    w.Put(1, 1);      //   1: long blocks
    w.Put(0, 8);
    w.Put(0, 1);      //   2: short blocks
    w.Put(0, 8);
    return w.Bytes();
}

Bytes makeWem(const Spec& s) {
    const bool be = s.bigEndian;
    Bytes vorb;
    put32(vorb, s.frames, be);
    put32(vorb, 0, be);  // loop start and end
    put32(vorb, 0, be);
    put32(vorb, 0, be);
    const Bytes setup = setupPacket(s.book);
    const uint32_t seekTable = 6;
    put32(vorb, seekTable, be);                                 // where the setup packet is
    put32(vorb, seekTable + 2 + uint32_t(setup.size()), be);    // where the audio is
    put32(vorb, 0, be);
    put32(vorb, 0, be);
    put32(vorb, 0, be);
    put32(vorb, 0x12345678, be);
    vorb.push_back(uint8_t(s.blockExp0));
    vorb.push_back(uint8_t(s.blockExp1));
    vorb.resize(s.vorbSize);

    Bytes fmt;
    put16(fmt, s.codec, be);
    put16(fmt, uint32_t(s.channels), be);
    put32(fmt, 48000, be);
    put32(fmt, 16000, be);  // bytes a second
    put16(fmt, 0, be);
    put16(fmt, 0, be);
    put16(fmt, s.vorbChunk ? 6 : 0x30, be);
    put16(fmt, 0, be);
    put32(fmt, 3, be);  // the channel layout
    if (!s.vorbChunk) fmt.insert(fmt.end(), vorb.begin(), vorb.end());

    Bytes data(seekTable, 0xee);
    put16(data, uint32_t(setup.size()), be);
    data.insert(data.end(), setup.begin(), setup.end());
    for (const auto& p : s.packets) {
        put16(data, uint32_t(p.size()), be);
        data.insert(data.end(), p.begin(), p.end());
    }

    Bytes w;
    putTag(w, be ? "RIFX" : "RIFF");
    put32(w, 0, be);  // filled in below
    putTag(w, "WAVE");
    putTag(w, "fmt ");
    put32(w, uint32_t(fmt.size()), be);
    w.insert(w.end(), fmt.begin(), fmt.end());
    if (s.vorbChunk) {
        putTag(w, "vorb");
        put32(w, uint32_t(vorb.size()), be);
        w.insert(w.end(), vorb.begin(), vorb.end());
    }
    putTag(w, "JUNK");  // a chunk to step over
    put32(w, 3, be);
    w.insert(w.end(), 3, 0);
    putTag(w, "data");
    put32(w, uint32_t(data.size()), be);
    w.insert(w.end(), data.begin(), data.end());
    Bytes size;
    put32(size, uint32_t(w.size() - 8), be);
    std::copy(size.begin(), size.end(), w.begin() + 4);
    return w;
}

// Seven silent packets: short, short, long, long, short, long, short.
// The first plays nothing; each after it plays a quarter of the last
// block and a quarter of its own: 128 + 576 + 1024 + 576 + 576 + 576.
const std::vector<Bytes> kSilence = {{0}, {2}, {1}, {1}, {0}, {1}, {0}};
const uint64_t kSilenceFrames = 3456;

void testHeader() {
    Spec s;
    s.packets = kSilence;
    s.frames = 3000;
    WemInfo info;
    std::string err;
    const Bytes w = makeWem(s);
    CHECK(ReadWemInfo(w, info, err));
    CHECK_EQ(info.channels, 2);
    CHECK_EQ(info.rate, 48000);
    CHECK_EQ(info.frames, 3000u);
    CHECK_EQ(info.bytesPerSecond, 16000u);
    CHECK(!info.bigEndian);
    CHECK(info.modified);
    CHECK_EQ(info.blockExp[0], 8);
    CHECK_EQ(info.blockExp[1], 11);
    CHECK_EQ(info.setup, 6u);
    CHECK_EQ(info.audio, uint32_t(8 + setupPacket(0).size()));
    CHECK(info.data + info.dataSize == w.size());
    CHECK(info.data > 0 && !std::memcmp(&w[info.data - 8], "data", 4));

    // Big-endian, and the 2011 layout with a vorb chunk, read the same.
    Spec be = s;
    be.bigEndian = true;
    WemInfo ib;
    CHECK(ReadWemInfo(makeWem(be), ib, err));
    CHECK(ib.bigEndian && ib.channels == 2 && ib.rate == 48000 && ib.frames == 3000 && ib.setup == info.setup &&
          ib.audio == info.audio && ib.dataSize == info.dataSize);
    Spec chunk = s;
    chunk.vorbChunk = true;
    WemInfo ic;
    CHECK(ReadWemInfo(makeWem(chunk), ic, err));
    CHECK(ic.frames == 3000 && ic.audio == info.audio && ic.blockExp[1] == 11);

    // One block size: packets are as Vorbis has them.
    Spec same = s;
    same.blockExp0 = same.blockExp1 = 9;
    CHECK(ReadWemInfo(makeWem(same), info, err) && !info.modified);

    // What's refused, each with a reason.
    auto refused = [&](const Bytes& bytes) {
        WemInfo i;
        std::string e;
        return !ReadWemInfo(bytes, i, e) && !e.empty() && i.channels >= 0;
    };
    CHECK(refused(Bytes()));
    CHECK(refused(pattern(4000, 9)));
    CHECK(refused(Bytes(w.begin(), w.begin() + 11)));
    CHECK(refused(Bytes(w.begin(), w.begin() + 40)));  // no data chunk
    Bytes ogg = w;
    std::memcpy(ogg.data(), "OggS", 4);
    CHECK(refused(ogg));
    Spec pcm = s;
    pcm.codec = 1;
    CHECK(refused(makeWem(pcm)));
    Spec old = s;  // an older Wwise: a vorb chunk of another size
    old.vorbChunk = true;
    old.vorbSize = 0x34;
    CHECK(refused(makeWem(old)));
    Spec noCh = s;
    noCh.channels = 0;
    CHECK(refused(makeWem(noCh)));
    Spec blocks = s;
    blocks.blockExp0 = 12;
    CHECK(refused(makeWem(blocks)));
    blocks.blockExp0 = 8;
    blocks.blockExp1 = 14;
    CHECK(refused(makeWem(blocks)));
    Bytes cut(w.begin(), w.begin() + long(info.data + 4));  // the data chunk ends inside the seek table
    CHECK(refused(cut));

    // Every shorter file, and junk in every byte of the header, is
    // refused or read without reading outside it (ASan and valgrind agree).
    const Bytes lib = library({plainBook()});
    for (size_t n = 0; n < w.size(); n++) {
        Bytes part(w.begin(), w.begin() + long(n)), o;
        WemToOgg(part, lib, o, err);
    }
    for (size_t i = 0; i < w.size(); i++) {
        Bytes bad = w, o;
        bad[i] ^= 0xff;
        WemToOgg(bad, lib, o, err);
        WemAudio a;
        DecodeWem(bad, lib, a, err);
    }
    CHECK(true);
}

void testRebuild() {
    const Bytes lib = library({sparseBook(), plainBook()});
    Spec s;
    s.book = 1;
    s.frames = 3400;
    // The packets carry bits after the mode number here, to see them moved.
    s.packets = {{0xa4, 0xc3}, {0x5e}, {0xa5, 0x3c, 0xf0}, {0x01}, {0xfc}, {0x81, 0x7e}, {0x00}};
    Bytes ogg;
    std::string err;
    uint64_t frames = 0;
    CHECK(WemToOgg(makeWem(s), lib, ogg, err, &frames));
    CHECK_EQ(frames, uint64_t(3400));  // the header's count, less than the packets hold

    std::vector<Page> pages;
    std::vector<Bytes> packets;
    CHECK(readOgg(ogg, pages, packets));
    CHECK_EQ(pages.size(), size_t(3));
    CHECK_EQ(packets.size(), size_t(10));
    if (pages.size() != 3 || packets.size() != 10) return;
    for (const auto& p : pages) CHECK(p.crcOk);
    CHECK_EQ(pages[0].flags, 2);
    CHECK_EQ(pages[1].flags, 0);
    CHECK_EQ(pages[2].flags, 4);
    CHECK_EQ(pages[1].granule, uint64_t(0));
    CHECK_EQ(pages[2].granule, uint64_t(3400));

    // The identification header.
    const Bytes& id = packets[0];
    CHECK_EQ(id.size(), size_t(30));
    if (id.size() == 30) {
        CHECK(!std::memcmp(id.data(), "\1vorbis\0\0\0\0\2", 12));
        CHECK(id[12] == 0x80 && id[13] == 0xbb && id[14] == 0 && id[15] == 0);  // 48000
        CHECK(id[20] == 0x00 && id[21] == 0xf4 && id[22] == 0x01 && id[23] == 0);  // 128000 bits a second
        CHECK_EQ(int(id[28]), 0xb8);  // blocks of 2^8 and 2^11
        CHECK_EQ(int(id[29]), 1);
    }
    CHECK(packets[1].size() > 7 && !std::memcmp(packets[1].data(), "\3vorbis", 7));

    // The setup header, field by field.
    const Bytes& setup = packets[2];
    CHECK(setup.size() > 7 && !std::memcmp(setup.data(), "\5vorbis", 7));
    if (setup.size() > 7) {
        BitReader r(setup.data() + 7, setup.size() - 7);
        CHECK_EQ(r.Get(8), 0u);          // one codebook,
        CHECK_EQ(r.Get(24), 0x564342u);  // in full
        CHECK_EQ(r.Get(16), 1u);
        CHECK_EQ(r.Get(24), 2u);
        CHECK_EQ(r.Get(2), 0u);
        CHECK_EQ(r.Get(10), 0u);  // two lengths
        CHECK_EQ(r.Get(4), 0u);
        CHECK_EQ(r.Get(6), 0u);   // one time transform
        CHECK_EQ(r.Get(16), 0u);
        CHECK_EQ(r.Get(6), 0u);   // one floor
        CHECK_EQ(r.Get(16), 1u);  // of type 1
        CHECK_EQ(r.Get(5), 1u);
        CHECK_EQ(r.Get(4 + 3 + 2), 0u);
        CHECK_EQ(r.Get(8), 1u);
        CHECK_EQ(r.Get(2), 0u);
        CHECK_EQ(r.Get(4), 8u);
        CHECK_EQ(r.Get(8), 128u);
        CHECK_EQ(r.Get(6), 0u);   // one residue
        CHECK_EQ(r.Get(16), 0u);  // of type 0
        CHECK_EQ(r.Get(24), 0u);
        CHECK_EQ(r.Get(24), 0u);
        CHECK_EQ(r.Get(24), 0u);
        CHECK_EQ(r.Get(6 + 8 + 3 + 1), 0u);
        CHECK_EQ(r.Get(6), 0u);   // one mapping
        CHECK_EQ(r.Get(16), 0u);  // of type 0
        CHECK_EQ(r.Get(1 + 1 + 2 + 8 + 8 + 8), 0u);
        CHECK_EQ(r.Get(6), 2u);   // three modes
        const uint32_t flags[3] = {0, 1, 0};
        for (uint32_t flag : flags) {
            CHECK_EQ(r.Get(1), flag);
            CHECK_EQ(r.Get(16), 0u);  // window type
            CHECK_EQ(r.Get(16), 0u);  // transform type
            CHECK_EQ(r.Get(8), 0u);
        }
        CHECK_EQ(r.Get(1), 1u);  // framing
        CHECK(!r.Failed());
        CHECK_EQ((r.Pos() + 7) / 8, setup.size() - 7);
    }

    // The audio packets: a 0 bit, the mode, the two window bits for a long
    // block, then everything after the mode number as it was.
    const bool isLong[7] = {false, false, true, true, false, true, false};
    for (size_t i = 0; i < 7; i++) {
        const Bytes& in = s.packets[i];
        const Bytes& out = packets[3 + i];
        const size_t bits = in.size() * 8 + (isLong[i] ? 3 : 1);
        CHECK_EQ(out.size(), (bits + 7) / 8);
        BitReader r(out.data(), out.size());
        CHECK_EQ(r.Get(1), 0u);
        CHECK_EQ(r.Get(2), uint32_t(in[0] & 3));
        if (isLong[i]) {
            CHECK_EQ(r.Get(1), uint32_t(i > 0 && isLong[i - 1]));
            CHECK_EQ(r.Get(1), uint32_t(i < 6 && isLong[i + 1]));
        }
        CHECK_EQ(r.Get(6), uint32_t(in[0] >> 2));
        for (size_t k = 1; k < in.size(); k++) CHECK_EQ(r.Get(8), uint32_t(in[k]));
        CHECK(!r.Failed());
    }

    // Unmodified packets (one block size) go through untouched.
    Spec same = s;
    same.blockExp0 = same.blockExp1 = 8;
    same.frames = 0;
    same.packets = {{0x00, 0x11}, {0x04}, {0x00}};  // type bit 0, then modes 0, 2, 0
    CHECK(WemToOgg(makeWem(same), lib, ogg, err, &frames));
    CHECK_EQ(frames, uint64_t(256));  // two packets' worth of half-blocks
    pages.clear();
    packets.clear();
    CHECK(readOgg(ogg, pages, packets));
    CHECK(packets.size() == 6 && packets[3] == same.packets[0] && packets[4] == same.packets[1] && packets[5] == same.packets[2]);

    // What can't be rebuilt.
    Spec bad = s;
    bad.book = 2;  // not in the library
    err.clear();
    CHECK(!WemToOgg(makeWem(bad), lib, ogg, err));
    CHECK(err.find("codebook 2") != std::string::npos);
    CHECK(!WemToOgg(makeWem(s), Bytes(), ogg, err));
    bad = s;
    bad.packets[3] = {0x03};  // a fourth mode
    CHECK(!WemToOgg(makeWem(bad), lib, ogg, err));
    bad = s;
    bad.packets.clear();
    CHECK(!WemToOgg(makeWem(bad), lib, ogg, err));  // no audio
    Bytes w = makeWem(s);
    WemInfo info;
    CHECK(ReadWemInfo(w, info, err));
    w[info.data + info.setup + 2 + 20] ^= 0x40;  // a bit of the setup packet: one of the mapping's reserved two
    err.clear();
    CHECK(!WemToOgg(w, lib, ogg, err));
    CHECK(err.find("reserved") != std::string::npos);
}

bool silent(const std::vector<int16_t>& pcm) {
    for (int16_t v : pcm)
        if (v) return false;
    return true;
}

void testDecode() {
    const Bytes lib = library({plainBook()});
    Spec s;
    s.packets = kSilence;
    std::string err;

    // No count in the header: everything the packets hold.
    WemAudio a;
    CHECK(DecodeWem(makeWem(s), lib, a, err));
    CHECK_EQ(a.channels, 2);
    CHECK_EQ(a.rate, 48000);
    CHECK_EQ(a.Frames(), size_t(kSilenceFrames));
    CHECK(silent(a.pcm));

    // The header's count cuts the end off, wherever it falls; a count
    // beyond what's there changes nothing.
    for (uint32_t frames : {1u, 100u, 128u, 129u, 704u, 2000u, 3400u, 3455u, 3456u, 3457u, 100000u}) {
        s.frames = frames;
        CHECK(DecodeWem(makeWem(s), lib, a, err));
        CHECK_EQ(a.Frames(), size_t(std::min<uint64_t>(frames, kSilenceFrames)));
        CHECK_EQ(a.pcm.size(), a.Frames() * 2);
    }

    // Big-endian and mono files.
    Spec be = s;
    be.bigEndian = true;
    be.frames = 3000;
    CHECK(DecodeWem(makeWem(be), lib, a, err));
    CHECK_EQ(a.Frames(), size_t(3000));
    Spec mono = s;
    mono.channels = 1;
    mono.frames = 0;
    CHECK(DecodeWem(makeWem(mono), lib, a, err));
    CHECK_EQ(a.channels, 1);
    CHECK_EQ(a.pcm.size(), size_t(kSilenceFrames));

    // A file cut short plays what it has: here the last packet is missing
    // its only byte, then the one before loses its too.
    s.frames = 0;
    Bytes w = makeWem(s);
    w.pop_back();
    CHECK(DecodeWem(w, lib, a, err));
    CHECK_EQ(a.Frames(), size_t(kSilenceFrames - 576));
    w.resize(w.size() - 3);
    CHECK(DecodeWem(w, lib, a, err));
    CHECK_EQ(a.Frames(), size_t(kSilenceFrames - 2 * 576));

    // An empty packet ends the audio as well.
    Spec gap = s;
    gap.packets = {{0}, {2}, {1}, {}, {1}, {0}, {1}, {0}};
    CHECK(DecodeWem(makeWem(gap), lib, a, err));
    CHECK_EQ(a.Frames(), size_t(128 + 576));

    // In pieces: the same length, however it's asked for.
    s.frames = 3400;
    WemDecoder d;
    CHECK_EQ(d.Read(nullptr, 10), size_t(0));  // not open
    CHECK(d.Open(makeWem(s), lib, err));
    CHECK_EQ(d.Channels(), 2);
    CHECK_EQ(d.Rate(), 48000);
    CHECK_EQ(d.Frames(), uint64_t(3400));
    std::vector<int16_t> buf(1000 * 2, 1);
    size_t total = 0, sizes[] = {1, 127, 1000, 600, 1000, 1000, 1000};
    for (size_t want : sizes) {
        const size_t got = d.Read(buf.data(), want);
        CHECK(got == want || total + got == 3400);
        for (size_t i = 0; i < got * 2; i++)
            if (buf[i]) total = 99999;
        total += got;
    }
    CHECK_EQ(total, size_t(3400));
    CHECK_EQ(d.Read(buf.data(), 10), size_t(0));
    CHECK(d.Open(makeWem(s), lib, err));  // open again: from the start
    CHECK_EQ(d.Read(buf.data(), 1000), size_t(1000));
    CHECK(!d.Open(Bytes(100, 0), lib, err));
    CHECK_EQ(d.Frames(), uint64_t(0));
    CHECK_EQ(d.Read(buf.data(), 10), size_t(0));

    // A setup stb_vorbis won't take (a codebook whose lengths can't be a
    // prefix code: three entries of length 1) is an error, not a crash.
    const Bytes badLib = library({plainBook(3, 1)});
    err.clear();
    CHECK(!DecodeWem(makeWem(s), badLib, a, err));
    CHECK(!err.empty());
    CHECK(a.pcm.empty());

    // Hours of silence in a few kilobytes is refused, not allocated.
    Spec bomb = s;
    bomb.frames = 0;
    bomb.packets.assign(200000, Bytes{1});
    err.clear();
    CHECK(!DecodeWem(makeWem(bomb), lib, a, err));
    CHECK(err.find("hour") != std::string::npos);
}

Bytes readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), {});
}

// testRealFile decodes a real song when SHREDLINE_TEST_WEM names its .wem
// (with the codebook library from SHREDLINE_WEM_CODEBOOKS, or where the
// build fetches it to). Songs aren't ours to put in the repo.
void testRealFile() {
    const char* path = std::getenv("SHREDLINE_TEST_WEM");
    if (!path || !*path) return;
    const char* books = std::getenv("SHREDLINE_WEM_CODEBOOKS");
    const Bytes w = readFile(path), lib = readFile(books && *books ? books : "build/wwise/packed_codebooks_aoTuV_603.bin");
    CHECK(!w.empty());
    CHECK(!lib.empty());
    WemInfo info;
    WemAudio a;
    std::string err;
    CHECK(ReadWemInfo(w, info, err));
    CHECK(DecodeWem(w, lib, a, err));
    if (!err.empty()) std::printf("%s: %s\n", path, err.c_str());
    CHECK_EQ(a.channels, info.channels);
    CHECK_EQ(a.rate, info.rate);
    CHECK_EQ(a.Frames(), size_t(info.frames));
    // It's music: loud somewhere, and not stuck at the limits.
    double sum = 0;
    size_t clipped = 0;
    for (int16_t v : a.pcm) {
        sum += double(v) * v;
        if (v == 32767 || v == -32768) clipped++;
    }
    const double rms = a.pcm.empty() ? 0 : std::sqrt(sum / double(a.pcm.size()));
    CHECK(rms > 300 && rms < 16000);
    CHECK(clipped < a.pcm.size() / 1000);
    std::printf("%s: %d channels, %d Hz, %zu frames, RMS %.0f\n", path, a.channels, a.rate, a.Frames(), rms);

    // Decoded a piece at a time it's the same.
    WemDecoder d;
    CHECK(d.Open(w, lib, err));
    std::vector<int16_t> piece(4000 * size_t(a.channels));
    size_t at = 0;
    bool same = true;
    for (size_t got; (got = d.Read(piece.data(), 4000)) > 0; at += got)
        same = same && at + got <= a.Frames() &&
               !std::memcmp(piece.data(), &a.pcm[at * size_t(a.channels)], got * size_t(a.channels) * 2);
    CHECK(same);
    CHECK_EQ(at, a.Frames());
}

}  // namespace

void RunWemTests() {
    testBits();
    testOgg();
    testCodebooks();
    testHeader();
    testRebuild();
    testDecode();
    testRealFile();
}
