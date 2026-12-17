#include "psarc.h"

#include <algorithm>
#include <cstring>

#include "gp.h"
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz/miniz.h"

namespace fw {

namespace {

// The AES S-box, worked out rather than typed in: each byte's inverse in
// GF(2^8), through the affine map. p walks the field's non-zero elements
// by multiplying by 3; q walks back by dividing by 3, so q = 1/p.
std::array<uint8_t, 256> makeSbox() {
    std::array<uint8_t, 256> s{};
    auto rotl = [](uint8_t x, int n) { return uint8_t((x << n) | (x >> (8 - n))); };
    uint8_t p = 1, q = 1;
    do {
        p = uint8_t(p ^ uint8_t(p << 1) ^ ((p & 0x80) ? 0x1B : 0));
        q = uint8_t(q ^ (q << 1));
        q = uint8_t(q ^ (q << 2));
        q = uint8_t(q ^ (q << 4));
        if (q & 0x80) q ^= 0x09;
        s[p] = uint8_t(q ^ rotl(q, 1) ^ rotl(q, 2) ^ rotl(q, 3) ^ rotl(q, 4) ^ 0x63);
    } while (p != 1);
    s[0] = 0x63;
    return s;
}

const std::array<uint8_t, 256>& sbox() {
    static const auto s = makeSbox();
    return s;
}

uint8_t xtime(uint8_t x) { return uint8_t((x << 1) ^ ((x & 0x80) ? 0x1B : 0)); }

uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint64_t be40(const uint8_t* p) { return uint64_t(p[0]) << 32 | be32(p + 1); }
void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 3; i >= 0; i--) out.push_back(uint8_t(v >> (8 * i)));
}
void put40(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 4; i >= 0; i--) out.push_back(uint8_t(v >> (8 * i)));
}

// cfb runs CFB-128 over data: each block of keystream is the cipher of the
// block of ciphertext before it (the IV, zero, for the first).
std::vector<uint8_t> cfb(const std::array<uint8_t, 32>& key, const std::vector<uint8_t>& in, bool decrypt) {
    Aes256 aes(key);
    std::vector<uint8_t> out(in.size());
    uint8_t prev[16] = {}, ks[16];
    for (size_t i = 0; i < in.size(); i += 16) {
        aes.EncryptBlock(prev, ks);
        size_t n = std::min<size_t>(16, in.size() - i);
        for (size_t j = 0; j < n; j++) out[i + j] = in[i + j] ^ ks[j];
        const uint8_t* cipher = decrypt ? &in[i] : &out[i];
        if (n == 16) std::memcpy(prev, cipher, 16);
    }
    return out;
}

// How many bytes a block's stored size takes in the table: enough for
// sizes up to the block size (whose own value is written as 0).
int sizeBytes(uint32_t blockSize) {
    int b = 1;
    while (b < 4 && (uint64_t(1) << (8 * b)) < blockSize) b++;
    return b;
}

}  // namespace

const std::array<uint8_t, 32> kPsarcKey = {0xC5, 0x3D, 0xB2, 0x38, 0x70, 0xA1, 0xA2, 0xF7, 0x1C, 0xAE, 0x64,
                                            0x06, 0x1F, 0xDD, 0x0E, 0x11, 0x57, 0x30, 0x9D, 0xC8, 0x52, 0x04,
                                            0xD4, 0xC5, 0xBF, 0xDF, 0x25, 0x09, 0x0D, 0xF2, 0x57, 0x2C};

Aes256::Aes256(const std::array<uint8_t, 32>& key) {
    // AES-256 key expansion: 60 words from the key's 8.
    const auto& s = sbox();
    std::memcpy(rk_.data(), key.data(), 32);
    uint8_t rcon = 1;
    for (int i = 8; i < 60; i++) {
        uint8_t t[4];
        std::memcpy(t, &rk_[size_t(4 * (i - 1))], 4);
        if (i % 8 == 0) {
            uint8_t r = t[0];
            t[0] = uint8_t(s[t[1]] ^ rcon);
            t[1] = s[t[2]];
            t[2] = s[t[3]];
            t[3] = s[r];
            rcon = xtime(rcon);
        } else if (i % 8 == 4) {
            for (auto& b : t) b = s[b];
        }
        for (int j = 0; j < 4; j++) rk_[size_t(4 * i + j)] = rk_[size_t(4 * (i - 8) + j)] ^ t[j];
    }
}

void Aes256::EncryptBlock(const uint8_t in[16], uint8_t out[16]) const {
    const auto& s = sbox();
    uint8_t st[16];  // column by column: st[row + 4 * column]
    for (int i = 0; i < 16; i++) st[i] = in[i] ^ rk_[size_t(i)];
    for (int round = 1; round <= 14; round++) {
        uint8_t t[16];
        // SubBytes and ShiftRows together: row r moves left by r.
        for (int c = 0; c < 4; c++)
            for (int r = 0; r < 4; r++) t[r + 4 * c] = s[st[r + 4 * ((c + r) % 4)]];
        if (round < 14)
            for (int c = 0; c < 4; c++) {  // MixColumns
                uint8_t* a = &t[4 * c];
                uint8_t all = a[0] ^ a[1] ^ a[2] ^ a[3], a0 = a[0];
                a[0] ^= all ^ xtime(uint8_t(a[0] ^ a[1]));
                a[1] ^= all ^ xtime(uint8_t(a[1] ^ a[2]));
                a[2] ^= all ^ xtime(uint8_t(a[2] ^ a[3]));
                a[3] ^= all ^ xtime(uint8_t(a[3] ^ a0));
            }
        for (int i = 0; i < 16; i++) st[i] = t[i] ^ rk_[size_t(16 * round + i)];
    }
    std::memcpy(out, st, 16);
}

std::vector<uint8_t> CfbDecrypt(const std::array<uint8_t, 32>& key, const std::vector<uint8_t>& data) { return cfb(key, data, true); }
std::vector<uint8_t> CfbEncrypt(const std::array<uint8_t, 32>& key, const std::vector<uint8_t>& data) { return cfb(key, data, false); }

Psarc::Psarc(std::vector<uint8_t> data) : data_(std::move(data)) {
    const auto& d = data_;
    if (d.size() < 32 || std::memcmp(d.data(), "PSAR", 4) != 0) throw FormatError("not a .psarc archive");
    if (std::memcmp(d.data() + 8, "zlib", 4) != 0) throw FormatError(".psarc: not zlib compressed");
    const uint32_t tocLength = be32(&d[12]), entrySize = be32(&d[16]), count = be32(&d[20]), flags = be32(&d[28]);
    blockSize_ = be32(&d[24]);
    if (tocLength < 32 || tocLength > d.size() || entrySize < 30 || count == 0 || blockSize_ == 0 ||
        uint64_t(count) * entrySize > tocLength - 32)
        throw FormatError(".psarc: broken table of contents");
    std::vector<uint8_t> toc(d.begin() + 32, d.begin() + tocLength);
    if (flags & 4) toc = CfbDecrypt(kPsarcKey, toc);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* e = &toc[size_t(i) * entrySize];
        entries_.push_back({be32(e + 16), be40(e + 20), be40(e + 25)});
    }
    const int sb = sizeBytes(blockSize_);
    for (size_t p = size_t(count) * entrySize; p + size_t(sb) <= toc.size(); p += size_t(sb)) {
        uint32_t v = 0;
        for (int k = 0; k < sb; k++) v = v << 8 | toc[p + size_t(k)];
        sizes_.push_back(v);
    }
    // Entry 0 lists the others' names, a line each.
    std::vector<uint8_t> list = read(entries_[0]);
    std::string cur;
    for (uint8_t c : list) {
        if (c == '\n' || c == '\r') {
            if (!cur.empty()) names_.push_back(cur);
            cur.clear();
        } else
            cur += char(c);
    }
    if (!cur.empty()) names_.push_back(cur);
    if (names_.size() + 1 != entries_.size()) throw FormatError(".psarc: its names don't match its files");
}

bool Psarc::Has(const std::string& name) const { return std::find(names_.begin(), names_.end(), name) != names_.end(); }

std::vector<uint8_t> Psarc::Read(const std::string& name) const {
    auto it = std::find(names_.begin(), names_.end(), name);
    if (it == names_.end()) throw FormatError(".psarc: no " + name);
    return read(entries_[size_t(it - names_.begin()) + 1]);
}

std::vector<uint8_t> Psarc::read(const Entry& e) const {
    std::vector<uint8_t> out;
    if (e.offset > data_.size()) throw FormatError(".psarc: a file lies outside it");
    out.reserve(size_t(e.length));
    uint64_t at = e.offset;
    size_t block = e.block;
    std::vector<uint8_t> buf(blockSize_);
    while (out.size() < e.length) {
        if (block >= sizes_.size()) throw FormatError(".psarc: a file runs past its blocks");
        const uint32_t z = sizes_[block++];
        const uint64_t stored = z == 0 ? blockSize_ : z;
        if (at + stored > data_.size()) throw FormatError(".psarc: a file runs past its end");
        const uint8_t* p = &data_[size_t(at)];
        at += stored;
        const size_t want = size_t(std::min<uint64_t>(blockSize_, e.length - out.size()));
        // A block is stored as it is when squeezing it didn't help: a full
        // block (size 0), or one that doesn't start as a zlib stream does.
        size_t n = TINFL_DECOMPRESS_MEM_TO_MEM_FAILED;
        if (z != 0 && stored >= 2 && p[0] == 0x78) n = tinfl_decompress_mem_to_mem(buf.data(), buf.size(), p, size_t(stored), TINFL_FLAG_PARSE_ZLIB_HEADER);
        if (n != TINFL_DECOMPRESS_MEM_TO_MEM_FAILED)
            out.insert(out.end(), buf.begin(), buf.begin() + long(std::min(n, want)));
        else
            out.insert(out.end(), p, p + std::min<size_t>(size_t(stored), want));
    }
    return out;
}

std::vector<uint8_t> MakePsarc(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files, uint32_t blockSize) {
    std::vector<std::vector<uint8_t>> contents;
    std::string list;
    for (const auto& f : files) list += (list.empty() ? "" : "\n") + f.first;
    contents.emplace_back(list.begin(), list.end());
    for (const auto& f : files) contents.push_back(f.second);

    std::vector<uint8_t> body;
    std::vector<uint32_t> sizes;
    struct Placed {
        uint32_t block;
        uint64_t length, offset;
    };
    std::vector<Placed> placed;
    for (const auto& c : contents) {
        placed.push_back({uint32_t(sizes.size()), c.size(), body.size()});
        for (size_t at = 0; at < c.size(); at += blockSize) {
            size_t n = std::min<size_t>(blockSize, c.size() - at);
            mz_ulong zn = mz_compressBound(mz_ulong(n));
            std::vector<uint8_t> z(zn);
            if (mz_compress2(z.data(), &zn, &c[at], mz_ulong(n), 9) == MZ_OK && zn < n) {
                body.insert(body.end(), z.begin(), z.begin() + long(zn));
                sizes.push_back(uint32_t(zn));
            } else {
                body.insert(body.end(), c.begin() + long(at), c.begin() + long(at + n));
                sizes.push_back(n == blockSize ? 0 : uint32_t(n));
            }
        }
    }
    const int sb = sizeBytes(blockSize);
    const uint32_t tocLength = uint32_t(32 + 30 * contents.size() + size_t(sb) * sizes.size());
    std::vector<uint8_t> toc;
    for (const auto& p : placed) {
        toc.insert(toc.end(), 16, 0);  // the name's MD5, which readers don't need
        put32(toc, p.block);
        put40(toc, p.length);
        put40(toc, p.offset + tocLength);
    }
    for (uint32_t s : sizes)
        for (int k = sb - 1; k >= 0; k--) toc.push_back(uint8_t(s >> (8 * k)));
    std::vector<uint8_t> out = {'P', 'S', 'A', 'R'};
    put32(out, 0x00010004);
    out.insert(out.end(), {'z', 'l', 'i', 'b'});
    put32(out, tocLength);
    put32(out, 30);
    put32(out, uint32_t(contents.size()));
    put32(out, blockSize);
    put32(out, 4);  // the table of contents is encrypted
    auto enc = CfbEncrypt(kPsarcKey, toc);
    out.insert(out.end(), enc.begin(), enc.end());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

}  // namespace fw
