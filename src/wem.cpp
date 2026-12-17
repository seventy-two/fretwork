// Wwise Vorbis to Ogg Vorbis to PCM: see wem.h. The rebuilding of the
// setup header, codebooks and packets follows ww2ogg by Adam Gashlin
// (BSD 3-clause: res/ww2ogg-COPYING); the decoding is stb_vorbis.
#include "wem.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstring>
#include <new>

#define STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis/stb_vorbis.c"

namespace fw {

namespace {

bool fail(std::string& err, const std::string& why) {
    err = why;
    return false;
}

uint32_t rd16(const uint8_t* p, bool bigEndian) {
    return bigEndian ? uint32_t(p[0]) << 8 | p[1] : uint32_t(p[1]) << 8 | p[0];
}

uint32_t rd32(const uint8_t* p, bool bigEndian) {
    return bigEndian ? rd16(p, true) << 16 | rd16(p + 2, true) : rd16(p + 2, false) << 16 | rd16(p, false);
}

// ilog is Vorbis's: the number of bits needed to hold v.
int ilog(uint32_t v) {
    int bits = 0;
    for (; v; v >>= 1) bits++;
    return bits;
}

// lookupValues is Vorbis's lookup1_values: the most values per dimension
// a lookup table of type 1 can have, the largest v with v^dimensions ≤ entries.
uint32_t lookupValues(uint32_t entries, uint32_t dimensions) {
    if (dimensions == 0) return 0;
    for (uint32_t v = 0;; v++) {
        uint64_t next = 1;  // (v + 1)^dimensions, as far as it matters
        for (uint32_t d = 0; d < dimensions && next <= entries; d++) next *= v + 1;
        if (next > entries) return v;
    }
}

// Copier moves fields that are the same in both forms from one to the other.
struct Copier {
    wem::BitReader& in;
    wem::BitWriter& out;
    uint32_t operator()(int bits) {
        uint32_t v = in.Get(bits);
        out.Put(v, bits);
        return v;
    }
};

}  // namespace

namespace wem {

uint32_t BitReader::Get(int bits) {
    uint32_t v = 0;
    for (int i = 0; i < bits; i++) {
        if (pos_ >= bits_) {
            failed_ = true;
            break;
        }
        v |= uint32_t((p_[pos_ >> 3] >> (pos_ & 7)) & 1) << i;
        pos_++;
    }
    return v;
}

void BitWriter::Put(uint32_t v, int bits) {
    while (bits > 0) {
        int used = int(bits_ & 7);
        if (used == 0) bytes_.push_back(0);
        int take = std::min(bits, 8 - used);
        bytes_.back() |= uint8_t((v & ((1u << take) - 1)) << used);
        v >>= take;
        bits -= take;
        bits_ += size_t(take);
    }
}

void BitWriter::PutBytes(const void* p, size_t n) {
    auto* b = static_cast<const uint8_t*>(p);
    int used = int(bits_ & 7);
    if (used == 0) {
        bytes_.insert(bytes_.end(), b, b + n);
    } else {
        // Each byte straddles two of ours.
        bytes_.reserve(bytes_.size() + n);
        for (size_t i = 0; i < n; i++) {
            bytes_.back() |= uint8_t(b[i] << used);
            bytes_.push_back(uint8_t(b[i] >> (8 - used)));
        }
    }
    bits_ += n * 8;
}

uint32_t OggCrc(const uint8_t* p, size_t n) {
    // CRC-32 with the polynomial 0x04c11db7, high bit first, starting
    // from zero and not inverted at the end.
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t r = i << 24;
            for (int k = 0; k < 8; k++) r = (r << 1) ^ ((r & 0x80000000u) ? 0x04c11db7u : 0u);
            t[i] = r;
        }
        return t;
    }();
    uint32_t crc = 0;
    for (size_t i = 0; i < n; i++) crc = (crc << 8) ^ table[((crc >> 24) ^ p[i]) & 0xff];
    return crc;
}

// A page is ended once it holds this much, as libogg does.
static constexpr size_t kPageFill = 4096;

void OggWriter::Packet(const uint8_t* p, size_t n, uint64_t granule) {
    if (body_.size() >= kPageFill) page(false, false);
    // A packet is cut into segments of 255 bytes; one shorter than that
    // (empty, if need be) says it has ended. A page holds 255 segments, so
    // a long packet carries on in the next.
    size_t segments = n / 255 + 1;
    for (size_t i = 0; i < segments; i++) {
        if (lacing_.size() == 255) page(i > 0, false);
        size_t len = i + 1 < segments ? 255 : n % 255;
        lacing_.push_back(uint8_t(len));
        if (len) body_.insert(body_.end(), p + i * 255, p + i * 255 + len);
    }
    granule_ = granule;
    ended_ = true;
}

void OggWriter::page(bool midPacket, bool last) {
    if (lacing_.empty()) return;
    // A page's position is that of the last packet to end in it; all ones
    // if none does.
    const uint64_t granule = ended_ ? granule_ : ~uint64_t(0);
    uint8_t head[27] = {'O', 'g', 'g', 'S', 0};
    head[5] = uint8_t((continued_ ? 1 : 0) | (seq_ == 0 ? 2 : 0) | (last ? 4 : 0));
    for (int i = 0; i < 8; i++) head[6 + i] = uint8_t(granule >> (8 * i));
    for (int i = 0; i < 4; i++) head[14 + i] = uint8_t(serial_ >> (8 * i));
    for (int i = 0; i < 4; i++) head[18 + i] = uint8_t(seq_ >> (8 * i));
    head[26] = uint8_t(lacing_.size());

    const size_t at = out_.size();
    out_.insert(out_.end(), head, head + 27);
    out_.insert(out_.end(), lacing_.begin(), lacing_.end());
    out_.insert(out_.end(), body_.begin(), body_.end());
    const uint32_t crc = OggCrc(&out_[at], out_.size() - at);
    for (int i = 0; i < 4; i++) out_[at + 22 + size_t(i)] = uint8_t(crc >> (8 * i));

    seq_++;
    lacing_.clear();
    body_.clear();
    ended_ = false;
    continued_ = midPacket;
}

bool FindCodebook(const std::vector<uint8_t>& library, uint32_t id, const uint8_t*& book, size_t& size) {
    const size_t n = library.size();
    if (n < 8) return false;
    const size_t table = rd32(&library[n - 4], false);
    if (table > n - 4 || (n - table) % 4) return false;
    const size_t count = (n - table) / 4 - 1;
    if (id >= count) return false;
    const size_t from = rd32(&library[table + size_t(id) * 4], false), to = rd32(&library[table + size_t(id) * 4 + 4], false);
    if (from >= to || to > table) return false;
    book = &library[from];
    size = to - from;
    return true;
}

bool RebuildCodebook(const uint8_t* book, size_t size, BitWriter& out, std::string& err) {
    BitReader in(book, size);
    Copier copy{in, out};

    // Wwise: 4 bits of dimensions and 14 of entries. Vorbis: the sync
    // pattern "BCV", then 16 and 24.
    const uint32_t dimensions = in.Get(4), entries = in.Get(14);
    out.Put(0x564342, 24);
    out.Put(dimensions, 16);
    out.Put(entries, 24);

    // The codeword lengths.
    if (copy(1)) {
        // In order of length: the first length, then how many entries have
        // each length after it. Unchanged.
        copy(5);
        uint32_t done = 0;
        while (done < entries && !in.Failed()) done += copy(ilog(entries - done));
        if (done > entries) return fail(err, "a codebook lists more lengths than it has entries");
    } else {
        // One by one. Wwise says how many bits each length takes (Vorbis
        // always spends 5) and, as Vorbis does, whether unused entries are
        // flagged.
        const int lengthBits = int(in.Get(3));
        const bool sparse = copy(1) != 0;
        if (lengthBits == 0 || lengthBits > 5) return fail(err, "a codebook has a nonsense codeword length size");
        for (uint32_t i = 0; i < entries; i++)
            if (!sparse || copy(1)) out.Put(in.Get(lengthBits), 5);
    }

    // The values the entries stand for: Wwise keeps one bit for the type of
    // table (none or type 1) where Vorbis has four; the table is unchanged.
    const uint32_t lookup = in.Get(1);
    out.Put(lookup, 4);
    if (lookup == 1) {
        copy(32);  // the least value
        copy(32);  // the step
        const int valueBits = int(copy(4)) + 1;
        copy(1);   // whether values accumulate
        const uint32_t values = lookupValues(entries, dimensions);
        for (uint32_t i = 0; i < values; i++) copy(valueBits);
    }

    if (in.Failed()) return fail(err, "a codebook is cut short");
    // Each codebook in the library is padded to a whole byte, with a byte
    // of padding when it already ends on one.
    if (in.Pos() / 8 + 1 != size) return fail(err, "a codebook isn't the size the library says");
    return true;
}

bool RebuildSetup(const uint8_t* packet, size_t size, const std::vector<uint8_t>& library, int channels, BitWriter& out,
                  std::vector<bool>& longBlock, std::string& err) {
    BitReader in(packet, size);
    Copier copy{in, out};

    // Codebooks: Wwise has a 10-bit number for each, into the library.
    const uint32_t books = copy(8) + 1;
    for (uint32_t i = 0; i < books; i++) {
        const uint32_t id = in.Get(10);
        if (in.Failed()) return fail(err, "the setup packet is cut short");
        const uint8_t* book = nullptr;
        size_t bookSize = 0;
        if (!FindCodebook(library, id, book, bookSize))
            return fail(err, "codebook " + std::to_string(id) + " isn't in the codebook library");
        if (!RebuildCodebook(book, bookSize, out, err)) return false;
    }

    // Time domain transforms: Vorbis never used them but its header still
    // counts them (one, of type 0); Wwise leaves them out.
    out.Put(0, 6);
    out.Put(0, 16);

    // Floors. Vorbis gives each a 16-bit type; Wwise only has type 1, and
    // leaves the type out.
    const uint32_t floors = copy(6) + 1;
    for (uint32_t i = 0; i < floors; i++) {
        out.Put(1, 16);
        const uint32_t partitions = copy(5);
        uint32_t partitionClass[32];
        int maxClass = -1;
        for (uint32_t j = 0; j < partitions; j++) {
            partitionClass[j] = copy(4);
            maxClass = std::max(maxClass, int(partitionClass[j]));
        }
        uint32_t classDimensions[16];
        for (int j = 0; j <= maxClass; j++) {
            classDimensions[j] = copy(3) + 1;
            const uint32_t subclassBits = copy(2);
            if (subclassBits && copy(8) >= books) return fail(err, "a floor uses a codebook that isn't there");
            for (uint32_t k = 0; k < (1u << subclassBits); k++)
                if (copy(8) > books) return fail(err, "a floor uses a codebook that isn't there");  // book + 1; 0 is none
        }
        copy(2);  // the multiplier
        const int rangeBits = int(copy(4));
        for (uint32_t j = 0; j < partitions; j++)
            for (uint32_t k = 0; k < classDimensions[partitionClass[j]]; k++) copy(rangeBits);
    }

    // Residues: the type is 2 bits rather than 16.
    const uint32_t residues = copy(6) + 1;
    for (uint32_t i = 0; i < residues; i++) {
        const uint32_t type = in.Get(2);
        if (type > 2) return fail(err, "a residue has a type Vorbis doesn't");
        out.Put(type, 16);
        copy(24);  // begin
        copy(24);  // end
        copy(24);  // partition size
        const uint32_t classes = copy(6) + 1;
        if (copy(8) >= books) return fail(err, "a residue uses a codebook that isn't there");
        uint32_t cascade[64];
        for (uint32_t j = 0; j < classes; j++) {
            const uint32_t low = copy(3);
            const uint32_t high = copy(1) ? copy(5) : 0;
            cascade[j] = high << 3 | low;
        }
        for (uint32_t j = 0; j < classes; j++)
            for (int k = 0; k < 8; k++)
                if ((cascade[j] >> k & 1) && copy(8) >= books) return fail(err, "a residue uses a codebook that isn't there");
    }

    // Mappings: Vorbis's 16-bit type (always 0) is left out.
    const uint32_t mappings = copy(6) + 1;
    for (uint32_t i = 0; i < mappings; i++) {
        out.Put(0, 16);
        const uint32_t submaps = copy(1) ? copy(4) + 1 : 1;
        if (copy(1)) {  // channels coupled in pairs
            const uint32_t steps = copy(8) + 1;
            const int bits = ilog(uint32_t(channels - 1));
            for (uint32_t j = 0; j < steps; j++) {
                const uint32_t magnitude = copy(bits), angle = copy(bits);
                if (magnitude == angle || magnitude >= uint32_t(channels) || angle >= uint32_t(channels))
                    return fail(err, "a mapping couples channels that aren't there");
            }
        }
        if (copy(2)) return fail(err, "a mapping's reserved bits are set");
        if (submaps > 1)
            for (int j = 0; j < channels; j++)
                if (copy(4) >= submaps) return fail(err, "a mapping puts a channel in a submap that isn't there");
        for (uint32_t j = 0; j < submaps; j++) {
            copy(8);  // unused (a time transform)
            if (copy(8) >= floors) return fail(err, "a mapping uses a floor that isn't there");
            if (copy(8) >= residues) return fail(err, "a mapping uses a residue that isn't there");
        }
    }

    // Modes: each is a block size flag and a mapping; Vorbis also has a
    // window type and a transform type, both always 0.
    const uint32_t modes = copy(6) + 1;
    longBlock.clear();
    for (uint32_t i = 0; i < modes; i++) {
        longBlock.push_back(copy(1) != 0);
        out.Put(0, 16);
        out.Put(0, 16);
        if (copy(8) >= mappings) return fail(err, "a mode uses a mapping that isn't there");
    }
    out.Put(1, 1);  // the framing bit that ends a Vorbis header

    if (in.Failed()) return fail(err, "the setup packet is cut short");
    if ((in.Pos() + 7) / 8 != size) return fail(err, "the setup packet has more in it than expected");
    return true;
}

}  // namespace wem

bool ReadWemInfo(const std::vector<uint8_t>& wem, WemInfo& info, std::string& err) {
    info = WemInfo();
    const uint8_t* w = wem.data();
    const size_t n = wem.size();
    if (n < 12 || (std::memcmp(w, "RIFF", 4) && std::memcmp(w, "RIFX", 4)) || std::memcmp(w + 8, "WAVE", 4))
        return fail(err, "not a Wwise audio file (no RIFF WAVE header)");
    const bool be = info.bigEndian = w[3] == 'X';

    // The chunks. Sizes are taken as they come (Wwise doesn't pad odd ones)
    // and one that runs past the end of the file is cut there.
    size_t fmt = 0, fmtSize = 0, vorb = 0, vorbSize = 0;
    bool haveData = false;
    for (size_t at = 12; at + 8 <= n;) {
        const size_t body = at + 8, size = std::min(size_t(rd32(w + at + 4, be)), n - body);
        if (!std::memcmp(w + at, "fmt ", 4)) {
            fmt = body;
            fmtSize = size;
        } else if (!std::memcmp(w + at, "vorb", 4)) {
            vorb = body;
            vorbSize = size;
        } else if (!std::memcmp(w + at, "data", 4)) {
            info.data = body;
            info.dataSize = size;
            haveData = true;
        }
        at = body + size;
    }
    if (!fmt || fmtSize < 0x12 || !haveData) return fail(err, "not a Wwise audio file (no fmt or data chunk)");
    if (rd16(w + fmt, be) != 0xffff) return fail(err, "not Wwise Vorbis (some other codec)");
    info.channels = int(rd16(w + fmt + 2, be));
    info.rate = int(rd32(w + fmt + 4, be));
    info.bytesPerSecond = rd32(w + fmt + 8, be);

    // What Vorbis's identification header would have said, with where the
    // packets are. Since 2011 it's 0x2a bytes: at first a chunk of its
    // own, soon after the tail of a 0x42-byte fmt chunk.
    if (!vorb && fmtSize == 0x42) {
        vorb = fmt + 0x18;
        vorbSize = 0x2a;
    }
    if (!vorb || vorbSize != 0x2a) return fail(err, "an older kind of Wwise Vorbis, which isn't supported");
    info.frames = rd32(w + vorb, be);
    info.setup = rd32(w + vorb + 0x10, be);
    info.audio = rd32(w + vorb + 0x14, be);
    info.blockExp[0] = w[vorb + 0x28];
    info.blockExp[1] = w[vorb + 0x29];
    // Files with one block size for everything keep their packets as
    // Vorbis has them (vgmstream's finding; ww2ogg guesses from another
    // field). Rocksmith's have two sizes, 256 and 2048.
    info.modified = info.blockExp[0] != info.blockExp[1];

    if (info.channels < 1 || info.channels > 16 || info.rate < 1)
        return fail(err, "the header's channels or sample rate make no sense");
    if (info.blockExp[0] < 6 || info.blockExp[1] > 13 || info.blockExp[0] > info.blockExp[1])
        return fail(err, "the header's block sizes make no sense");
    // Room for the setup packet's two bytes of size, at least, before the audio.
    if (info.audio < 2 || info.setup > info.audio - 2 || info.audio > info.dataSize)
        return fail(err, "the header points outside the file");
    return true;
}

namespace {

// packetMode reads the mode number an audio packet starts with (after
// its type bit, if it still has one).
uint32_t packetMode(const uint8_t* p, size_t size, bool modified, int modeBits) {
    wem::BitReader in(p, size);
    if (!modified) in.Get(1);
    return in.Get(modeBits);
}

}  // namespace

bool WemToOgg(const std::vector<uint8_t>& wem, const std::vector<uint8_t>& codebooks, std::vector<uint8_t>& ogg,
              std::string& err, uint64_t* frames) {
    WemInfo info;
    if (!ReadWemInfo(wem, info, err)) return false;
    const uint8_t* data = wem.data() + info.data;
    const bool be = info.bigEndian;

    ogg.clear();
    ogg.reserve(wem.size() + wem.size() / 64 + 4096);
    wem::OggWriter pages(ogg);

    // The identification header, alone on the first page.
    {
        wem::BitWriter id;
        id.PutBytes("\1vorbis", 7);
        id.Put(0, 32);  // Vorbis version
        id.Put(uint32_t(info.channels), 8);
        id.Put(uint32_t(info.rate), 32);
        id.Put(0, 32);  // highest bit rate: not said
        id.Put(info.bytesPerSecond * 8, 32);
        id.Put(0, 32);  // lowest
        id.Put(uint32_t(info.blockExp[0]), 4);
        id.Put(uint32_t(info.blockExp[1]), 4);
        id.Put(1, 1);
        pages.Packet(id.Bytes().data(), id.Bytes().size(), 0);
        pages.Flush();
    }

    // The comment header: who made the stream, and no comments.
    {
        static const char vendor[] = "Shredline, from Wwise Vorbis";
        wem::BitWriter comment;
        comment.PutBytes("\3vorbis", 7);
        comment.Put(uint32_t(sizeof vendor - 1), 32);
        comment.PutBytes(vendor, sizeof vendor - 1);
        comment.Put(0, 32);
        comment.Put(1, 1);
        pages.Packet(comment.Bytes().data(), comment.Bytes().size(), 0);
    }

    // The setup header. Every Wwise packet starts with its size in two bytes.
    std::vector<bool> longBlock;
    {
        const size_t size = rd16(data + info.setup, be);  // ReadWemInfo checked there's room for these two bytes
        if (info.setup + 2 + size > info.audio) return fail(err, "the setup packet runs into the audio");
        wem::BitWriter setup;
        setup.PutBytes("\5vorbis", 7);
        if (!wem::RebuildSetup(data + info.setup + 2, size, codebooks, info.channels, setup, longBlock, err)) return false;
        pages.Packet(setup.Bytes().data(), setup.Bytes().size(), 0);
        pages.Flush();  // audio starts on a page of its own
    }
    const int modeBits = ilog(uint32_t(longBlock.size() - 1));

    // The audio packets, to the end of the data. Each decodes to a block
    // that overlaps its neighbours, so a packet adds a quarter of the
    // last block's size and a quarter of its own to what can be played,
    // and the first adds nothing.
    uint64_t pos = 0;
    uint32_t lastBlock = 0;
    bool lastLong = false;
    const uint64_t limit = info.frames ? info.frames : ~uint64_t(0);
    for (size_t at = info.audio; at + 2 <= info.dataSize && pos < limit;) {
        const size_t size = rd16(data + at, be);
        const uint8_t* p = data + at + 2;
        at += 2 + size;
        // A file cut short plays what it has; a packet of no bytes (none
        // has been seen) can only be the end too.
        if (at > info.dataSize || size == 0) break;

        const uint32_t mode = packetMode(p, size, info.modified, modeBits);
        if (mode >= longBlock.size()) return fail(err, "an audio packet has a mode the setup doesn't");
        const bool isLong = longBlock[mode];
        const uint32_t block = 1u << info.blockExp[isLong ? 1 : 0];
        if (lastBlock) pos += lastBlock / 4 + block / 4;
        const uint64_t granule = std::min(pos, limit);

        if (!info.modified) {
            pages.Packet(p, size, granule);
        } else {
            // Wwise's packet starts with the mode number. Vorbis's starts
            // with a 0 bit (an audio packet), then the mode number, then
            // for a long block one bit each for whether the block before
            // and the block after are long too (it shapes the overlap).
            // Everything else follows, now 1 or 3 bits further on.
            bool nextLong = false;
            if (isLong && at + 2 <= info.dataSize) {
                const size_t nextSize = rd16(data + at, be);
                if (nextSize > 0 && at + 2 + nextSize <= info.dataSize) {
                    const uint32_t nextMode = packetMode(data + at + 2, nextSize, true, modeBits);
                    nextLong = nextMode < longBlock.size() && longBlock[nextMode];
                }
            }
            wem::BitWriter packet;
            packet.Put(0, 1);
            packet.Put(mode, modeBits);
            if (isLong) {
                packet.Put(lastLong, 1);
                packet.Put(nextLong, 1);
            }
            packet.Put(uint32_t(p[0]) >> modeBits, 8 - modeBits);
            packet.PutBytes(p + 1, size - 1);
            pages.Packet(packet.Bytes().data(), packet.Bytes().size(), granule);
        }
        lastBlock = block;
        lastLong = isLong;
    }
    if (!lastBlock) return fail(err, "there's no audio in the file");
    pages.Finish();
    if (frames) *frames = std::min(pos, limit);
    return true;
}

WemDecoder::WemDecoder() = default;

WemDecoder::~WemDecoder() { close(); }

void WemDecoder::close() {
    if (vorbis_) stb_vorbis_close(vorbis_);
    vorbis_ = nullptr;
    ogg_.clear();
    channels_ = rate_ = 0;
    frames_ = done_ = 0;
    block_ = nullptr;
    blockLen_ = blockPos_ = 0;
}

bool WemDecoder::Open(const std::vector<uint8_t>& wem, const std::vector<uint8_t>& codebooks, std::string& err) {
    close();
    uint64_t frames = 0;
    if (!WemToOgg(wem, codebooks, ogg_, err, &frames)) return false;
    if (ogg_.size() > size_t(INT_MAX)) return fail(err, "the file is too big");
    int error = 0;
    vorbis_ = stb_vorbis_open_memory(ogg_.data(), int(ogg_.size()), &error, nullptr);
    if (!vorbis_) {
        // Most likely the wrong codebook library for this file: the
        // codebooks come out as valid-looking nonsense.
        close();
        return fail(err, "the rebuilt Vorbis stream doesn't decode (stb_vorbis error " + std::to_string(error) + ")");
    }
    const stb_vorbis_info vi = stb_vorbis_get_info(vorbis_);
    channels_ = vi.channels;
    rate_ = int(vi.sample_rate);
    frames_ = frames;
    return true;
}

namespace {

int16_t toInt16(float x) {
    float v = x * 32768.0f;
    v = std::max(-32768.0f, std::min(32767.0f, v));  // Vorbis overshoots a little; a NaN lands on a limit too
    return int16_t(int(v + (v < 0 ? -0.5f : 0.5f)));
}

}  // namespace

size_t WemDecoder::Read(int16_t* out, size_t frames) {
    size_t wrote = 0;
    while (vorbis_ && wrote < frames && done_ < frames_) {
        if (blockPos_ >= blockLen_) {
            // The next block: stb_vorbis's own buffers, good until the next call.
            int channels = 0;
            blockLen_ = stb_vorbis_get_frame_float(vorbis_, &channels, &block_);
            blockPos_ = 0;
            if (blockLen_ <= 0 || channels != channels_) {  // the end, or a packet that won't decode
                blockLen_ = 0;
                break;
            }
        }
        const size_t n = size_t(std::min<uint64_t>({frames - wrote, uint64_t(blockLen_ - blockPos_), frames_ - done_}));
        for (int c = 0; c < channels_; c++) {
            const float* from = block_[c] + blockPos_;
            int16_t* to = out + wrote * size_t(channels_) + c;
            for (size_t i = 0; i < n; i++) to[i * size_t(channels_)] = toInt16(from[i]);
        }
        blockPos_ += int(n);
        wrote += n;
        done_ += n;
    }
    return wrote;
}

bool DecodeWem(const std::vector<uint8_t>& wem, const std::vector<uint8_t>& codebooks, WemAudio& out, std::string& err) {
    out = WemAudio();
    WemDecoder decoder;
    if (!decoder.Open(wem, codebooks, err)) return false;
    // A few megabytes of silent packets could claim days of sound: refuse
    // anything that can't be a song before trying to hold it.
    static constexpr uint64_t kLongestSeconds = 3600;
    if (decoder.Frames() > kLongestSeconds * uint64_t(decoder.Rate())) return fail(err, "the audio is over an hour long");
    out.channels = decoder.Channels();
    out.rate = decoder.Rate();
    try {
        out.pcm.resize(size_t(decoder.Frames()) * size_t(out.channels));
    } catch (const std::bad_alloc&) {
        out = WemAudio();
        return fail(err, "not enough memory for the audio");
    }
    // A stream that stops decoding early keeps what it got.
    const size_t got = decoder.Read(out.pcm.data(), size_t(decoder.Frames()));
    out.pcm.resize(got * size_t(out.channels));
    return true;
}

}  // namespace fw
