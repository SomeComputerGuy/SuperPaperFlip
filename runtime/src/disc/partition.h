// SPDX-License-Identifier: MPL-2.0
// The game partition of the disc as the console reads it: by byte offset, decrypted.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace disc {

class Partition {
public:
    virtual ~Partition() = default;
    bool tries_again = false;  // a read that fails is done again after a moment, a few times: for the running game, whose drive may hiccup
    // Bytes that belong to no file are zero, whatever the source has there: the game reads a few bytes past the end of some
    // files and needs them so. That is also why a read that starts in a file gets nothing of the next one: rebuilt images have
    // them close together. false: a file cannot be read.
    bool read(uint64_t at, uint32_t size, uint8_t* to);
    // a whole file, by its name on the disc, e.g. "rel/relF.bin"; the main program is "/main.dol"
    bool file(const std::string& name, std::vector<uint8_t>& out);
    // where a file is, for read()
    bool find(const std::string& name, uint64_t& start, uint32_t& size) const;
    // the names that start and end so, in the order they have on the disc
    std::vector<std::string> names(const std::string& start, const std::string& end) const;
    // every file by its name, with where it is and its size, in the order of the disc, until `each` returns false
    template <typename F>
    void walk(F each) const {
        for (const auto& [at, part] : parts_)
            if (!each(part.name, at, part.size)) return;
    }
    // Reads from `fresh` from now on: the same disc, opened anew because its drive was gone meanwhile. false: its files are not the same
    bool renew(std::unique_ptr<Partition> fresh);
    // the partition's title metadata, which names the system version the game was made for
    const std::vector<uint8_t>& title_metadata() const { return metadata_; }

protected:
    struct Part {
        std::string name;  // of a file; the parts in front of the files are "/boot.bin", "/bi2.bin" and so on
        uint32_t size;
        bool operator==(const Part&) const = default;
    };
    // Where everything is, from the start of the partition (boot.bin) and its file table (fst.bin).
    bool lay_out(const std::vector<uint8_t>& boot, const std::vector<uint8_t>& table, uint32_t loader_size, uint32_t program_size, std::string& err);
    // `size` bytes from `from` on of the part that starts at `start` on the disc
    virtual bool read_part(uint64_t start, const Part& part, uint32_t from, uint32_t size, uint8_t* to) = 0;

    std::map<uint64_t, Part> parts_;  // by where they start on the disc
    std::vector<uint8_t> metadata_;

private:
    bool read_now(uint64_t at, uint32_t size, uint8_t* to);
    // read_part() of where it is read from now. A read that hangs in the one before holds up none in `fresh_`
    bool read_part_now(uint64_t start, const Part& part, uint32_t from, uint32_t size, uint8_t* to);

    std::shared_ptr<Partition> fresh_;
    std::mutex choosing_;  // fresh_
    std::mutex reading_;   // read_part(): the pages' music may still fade out while the game starts
};

// A partition unpacked to a folder, as Dolphin does it: sys/boot.bin, bi2.bin, apploader.img, main.dol and fst.bin,
// the files in files/, and tmd.bin. `incomplete`: the file that is missing or too short, if that is why it can't be opened
std::unique_ptr<Partition> open_folder(const std::string& folder, std::string& err, std::string* incomplete = nullptr);

}  // namespace disc
