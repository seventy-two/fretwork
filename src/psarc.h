// Rocksmith 2014's .psarc archives: a table of contents (encrypted with
// AES-256-CFB under a key the game ships, which community tools have
// published for years), then the files in zlib blocks. A song's archive
// holds its arrangements (XML, and the game's binary .sng), its audio
// (Wwise .wem) and art.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fw {

// Aes256 is the AES-256 block cipher's encrypting direction: all CFB and
// CTR modes need, either way round.
class Aes256 {
public:
    explicit Aes256(const std::array<uint8_t, 32>& key);
    void EncryptBlock(const uint8_t in[16], uint8_t out[16]) const;

private:
    std::array<uint8_t, 240> rk_{};  // 15 round keys
};

// CfbDecrypt and CfbEncrypt run AES-256 in CFB-128 mode with an all-zero
// IV, as a .psarc's table of contents is.
std::vector<uint8_t> CfbDecrypt(const std::array<uint8_t, 32>& key, const std::vector<uint8_t>& data);
std::vector<uint8_t> CfbEncrypt(const std::array<uint8_t, 32>& key, const std::vector<uint8_t>& data);

// The key the table of contents is encrypted with.
extern const std::array<uint8_t, 32> kPsarcKey;

class Psarc {
public:
    // Open reads an archive in memory (kept by the Psarc); it throws
    // FormatError (gp.h) if it isn't one.
    explicit Psarc(std::vector<uint8_t> data);

    const std::vector<std::string>& Names() const { return names_; }
    bool Has(const std::string& name) const;
    // Read is a file's contents; it throws FormatError if it's missing or
    // broken.
    std::vector<uint8_t> Read(const std::string& name) const;

private:
    struct Entry {
        uint32_t block = 0;  // its first block, an index into sizes_
        uint64_t length = 0, offset = 0;
    };
    std::vector<uint8_t> read(const Entry& e) const;

    std::vector<uint8_t> data_;
    std::vector<Entry> entries_;   // entry 0 is the list of names
    std::vector<uint32_t> sizes_;  // each block's stored size, 0 for a full block
    uint32_t blockSize_ = 65536;
    std::vector<std::string> names_;
};

// MakePsarc builds an archive (for tests): the files stored zlib
// compressed in blocks of blockSize, the table of contents encrypted.
std::vector<uint8_t> MakePsarc(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files, uint32_t blockSize = 65536);

}  // namespace fw
