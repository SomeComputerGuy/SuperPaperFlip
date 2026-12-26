// SPDX-License-Identifier: MPL-2.0
// The game partition of the disc as the console reads it: by byte offset, decrypted.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace disc {

class Partition {
public:
    virtual ~Partition() = default;
    // Bytes that belong to no file are zero: the game reads a few bytes past the end of some files and needs them so.
    // false: a file cannot be read
    virtual bool read(uint64_t at, uint32_t size, uint8_t* to) = 0;
    // the partition's title metadata, which names the system version the game was made for
    const std::vector<uint8_t>& title_metadata() const { return metadata_; }

protected:
    std::vector<uint8_t> metadata_;
};

// A partition unpacked to a folder, as Dolphin does it: sys/boot.bin, bi2.bin, apploader.img, main.dol and fst.bin,
// the files in files/, and tmd.bin.
std::unique_ptr<Partition> open_folder(const std::string& folder, std::string& err);

}  // namespace disc
