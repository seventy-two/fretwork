// Wwise Vorbis (.wem) audio, the recording inside a Rocksmith 2014 song,
// decoded to PCM.
//
// A .wem is Vorbis with everything a game doesn't need taken out: no Ogg
// pages, no identification or comment header, a setup header with its
// fixed fields removed and its codebooks swapped for index numbers into a
// library that ships with Wwise, and audio packets missing the few bits a
// decoder can work out from their neighbours. Decoding puts all of that
// back, giving an ordinary Ogg Vorbis stream, and hands it to stb_vorbis.
//
// The format was worked out by Adam Gashlin (hcs) for ww2ogg
// (https://github.com/hcs64/ww2ogg, BSD 3-clause, res/ww2ogg-COPYING),
// which this follows; vgmstream's Wwise reader filled in the header
// fields. The codebook library is ww2ogg's packed_codebooks_aoTuV_603.bin,
// fetched by the build (see Platform::WemCodebooks).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct stb_vorbis;

namespace fw {

// WemInfo is what a .wem's RIFF header says.
struct WemInfo {
    int channels = 0;
    int rate = 0;                 // Hz
    uint32_t frames = 0;          // sample frames in the whole stream
    uint32_t bytesPerSecond = 0;  // average, compressed
    bool bigEndian = false;       // RIFX: written for a console
    size_t data = 0, dataSize = 0;  // the data chunk, within the file
    uint32_t setup = 0;           // the setup packet, within data (a seek table comes first)
    uint32_t audio = 0;           // the first audio packet, within data
    int blockExp[2] = {0, 0};     // log2 of the short and the long block size
    // Modified packets have lost their packet type bit and, for long
    // blocks, the two bits saying how long the blocks either side are.
    bool modified = false;
};

// ReadWemInfo reads the header. Only the layout Wwise has written since
// 2011 is understood (two-byte packet headers, codebooks kept outside the
// file), which is what Rocksmith 2014 has; older ones are refused.
bool ReadWemInfo(const std::vector<uint8_t>& wem, WemInfo& info, std::string& err);

// WemToOgg rebuilds a .wem as an Ogg Vorbis stream any decoder can play.
// codebooks is the packed codebook library. frames, if wanted, gets the
// number of sample frames the stream plays.
bool WemToOgg(const std::vector<uint8_t>& wem, const std::vector<uint8_t>& codebooks, std::vector<uint8_t>& ogg,
              std::string& err, uint64_t* frames = nullptr);

// WemDecoder decodes a .wem a piece at a time, for a caller that wants to
// show progress or spread the work out.
class WemDecoder {
public:
    WemDecoder();
    ~WemDecoder();
    WemDecoder(const WemDecoder&) = delete;
    WemDecoder& operator=(const WemDecoder&) = delete;

    // Open takes what it needs from wem and codebooks: neither has to last.
    bool Open(const std::vector<uint8_t>& wem, const std::vector<uint8_t>& codebooks, std::string& err);
    int Channels() const { return channels_; }
    int Rate() const { return rate_; }
    // Frames is the length of the whole stream, in sample frames.
    uint64_t Frames() const { return frames_; }
    // Read decodes up to `frames` more sample frames into out, interleaved
    // (so out holds frames × Channels() samples), and returns how many it
    // wrote: fewer than asked only at the end of the stream.
    size_t Read(int16_t* out, size_t frames);

private:
    void close();

    std::vector<uint8_t> ogg_;
    stb_vorbis* vorbis_ = nullptr;
    int channels_ = 0, rate_ = 0;
    uint64_t frames_ = 0, done_ = 0;
    float** block_ = nullptr;  // stb_vorbis's last decoded block, by channel
    int blockLen_ = 0, blockPos_ = 0;
};

// WemAudio is a decoded stream: 16-bit samples, interleaved, at the
// stream's own rate (Rocksmith's is 48 kHz stereo).
struct WemAudio {
    int channels = 0;
    int rate = 0;
    std::vector<int16_t> pcm;
    size_t Frames() const { return channels > 0 ? pcm.size() / size_t(channels) : 0; }
};

// DecodeWem decodes a whole .wem into memory. Sixteen bits rather than
// floats halves the memory (a four-minute song is 46 MB) and loses nothing
// that Vorbis hadn't already; the rate is left alone because a player that
// changes speed has to resample as it plays anyway.
bool DecodeWem(const std::vector<uint8_t>& wem, const std::vector<uint8_t>& codebooks, WemAudio& out, std::string& err);

// The parts, public for the tests.
namespace wem {

// BitReader reads Vorbis's bit packing: values start at the low bit of
// each byte and are stored low bits first.
class BitReader {
public:
    BitReader(const uint8_t* p, size_t n) : p_(p), bits_(n * 8) {}
    // Get reads a value of 0–32 bits. Past the end it returns zero bits
    // and Failed() says so from then on.
    uint32_t Get(int bits);
    bool Failed() const { return failed_; }
    size_t Pos() const { return pos_; }  // in bits

private:
    const uint8_t* p_;
    size_t bits_, pos_ = 0;
    bool failed_ = false;
};

// BitWriter writes the same packing.
class BitWriter {
public:
    void Put(uint32_t v, int bits);  // the low `bits` (0–32) of v
    void PutBytes(const void* p, size_t n);
    // Bytes is what's been written, the last byte padded with zero bits.
    const std::vector<uint8_t>& Bytes() const { return bytes_; }
    size_t Bits() const { return bits_; }

private:
    std::vector<uint8_t> bytes_;
    size_t bits_ = 0;
};

// OggCrc is Ogg's checksum of a page (with its checksum field zeroed).
uint32_t OggCrc(const uint8_t* p, size_t n);

// OggWriter lays packets out in the pages of one Ogg stream.
class OggWriter {
public:
    explicit OggWriter(std::vector<uint8_t>& out, uint32_t serial = 1) : out_(out), serial_(serial) {}
    // Packet adds a packet; granule is the stream's sample position once
    // it has been decoded (0 for headers).
    void Packet(const uint8_t* p, size_t n, uint64_t granule);
    // Flush ends the page being filled, so the next packet starts a new one.
    void Flush() { page(false, false); }
    // Finish writes the last page, marked as the end of the stream.
    void Finish() { page(false, true); }

private:
    void page(bool midPacket, bool last);

    std::vector<uint8_t>& out_;
    uint32_t serial_, seq_ = 0;
    std::vector<uint8_t> lacing_, body_;
    uint64_t granule_ = 0;
    bool ended_ = false;      // a packet ends in the page being filled
    bool continued_ = false;  // the page being filled starts mid-packet
};

// FindCodebook looks a codebook up in a packed library: codebooks one
// after another, then a table of 32-bit offsets, one per codebook and one
// more for the end of the last, which is also where the table starts.
bool FindCodebook(const std::vector<uint8_t>& library, uint32_t id, const uint8_t*& book, size_t& size);

// RebuildCodebook reads one of the library's cut-down codebooks and
// writes it in full, as a Vorbis setup header has it.
bool RebuildCodebook(const uint8_t* book, size_t size, BitWriter& out, std::string& err);

// RebuildSetup turns Wwise's setup packet into the body of a Vorbis setup
// header (all that follows "\5vorbis"). longBlock gets, for each mode,
// whether its blocks are the long ones: the audio packets need that.
bool RebuildSetup(const uint8_t* packet, size_t size, const std::vector<uint8_t>& library, int channels, BitWriter& out,
                  std::vector<bool>& longBlock, std::string& err);

}  // namespace wem

}  // namespace fw
