// The player's copy of the disc, in any container nod reads (ISO, WBFS, WIA, RVZ, CISO, GCZ, NFS), whole or
// split, encrypted or not, with or without the update partition.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "partition.h"

struct NodHandle;

namespace disc {

class Image {
public:
    // an image, or the folder of a decrypted Wii U title with a Wii disc in it (its "content" or that
    // folder's .nfs file will do as well)
    // "fd:<number>": a file that is open already, which stays the caller's
    static std::unique_ptr<Image> open(const std::string& path, std::string& err);

    std::string game_id() const { return gameId_; }
    // the game's partition for the running game; the image must not be used beside it
    std::unique_ptr<Partition> partition(std::string& err) const;

private:
    using Handle = std::shared_ptr<NodHandle>;
    Handle game_;  // the data partition
    std::string gameId_;
};

// opens `path` as above; when it is an archive (zip, RAR, 7z, tar, or one file packed with gzip, bzip2, xz or
// zstd), its contents go to the folder `work`, which must stay as long as the image is used, and `path`
// becomes the image found there. They stay for the next time the same archive is opened, also by another process while
// this one uses them, and go when another file is opened. "": without unpacking. `stopped` ends the unpacking.
// `why` is set when the file need not be damaged: "space <bytes needed> <bytes free>", or the text for it: "game_locked" with a password, "game_over_4gb" where no file can be that large.
std::unique_ptr<Image> open_any(std::string& path, const std::string& work, std::string& err, const std::function<bool()>& stopped = nullptr, std::string* why = nullptr);

// Reads all of the game, from an image or an unpacked disc. An image has a checksum for each 1024 bytes, unless it was made without.
struct Checked {
    bool whole = false, sums = false, stopped = false;
    std::string part;  // the first file that is damaged
    std::string why;   // not "": the game cannot be opened; as open_any() says it, or "game_unreadable"
};
using GoesOn = std::function<bool(uint64_t done, uint64_t all)>;
Checked check(std::string path, const std::string& work, const GoesOn& goes_on);  // `work` as for open_any()

}  // namespace disc
