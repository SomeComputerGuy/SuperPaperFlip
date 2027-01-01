// SPDX-License-Identifier: MPL-2.0
// The console's system (IOS), as far as the game sees it: requests that arrive at four registers and are answered later
// through an interrupt. Follows runtime/ios/ipc.cpp and devices.cpp of The Conduit Recomp (MIT, licenses/LICENSE-conduit.txt;
// commit 2e6561533af1).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "../disc/partition.h"
#include "ppc.h"

namespace console {

struct IosState {
    uint32_t message, answer;     // CD000000, CD000008
    uint32_t control;             // CD000004, bits as below
    uint32_t reported, enabled;   // CD000030, CD000034
    uint32_t title;               // of the disc: the four letters of its game ID
    // An answer on its way; for a disc read, the read is made when the answer is due.
    struct Reply { uint64_t at; uint32_t request; int32_t result; uint32_t length; uint64_t offset; uint32_t target; } replies[32];
    uint32_t reply_count;
    uint32_t waiting;             // of them, the first ones: due, but the game has not taken the one before
    uint32_t drive_error;         // why the last request to the drive failed; 0: it did not
    uint64_t drive_free;          // when the last read that was asked for is over
    struct File { char path[64]; uint32_t position; uint32_t mode; } files[16];  // open files and devices; path "": free
};

// `disc` stays in use.
void ios_start(disc::Partition* disc, uint32_t title);
void ios_loaded();  // the machine is one from a save state: the disc is read again for the answers on their way
uint32_t requests_read(Cpu* c, uint32_t at);
void requests_write(Cpu* c, uint32_t at, uint32_t v);

// ---- ios_devices.cpp
constexpr int32_t kNoAnswer = INT32_MIN;  // the request stays open
struct Request {
    uint32_t command;  // 1 open, 2 close, 3 read, 4 write, 5 seek, 6 ioctl, 7 ioctlv
    uint32_t a[5];
};
struct Vector { uint32_t address, size; };
// Carries out a request and gives its result. A disc read is only noted in `reply`.
int32_t carry_out(const Request& request, uint32_t file, IosState::Reply& reply);

inline uint32_t cached(uint32_t address) { return address && address < 0x20000000 ? address | 0x80000000 : address; }

// ---- nand.cpp: the files in the console's memory. They live in the host's memory; one folder, that with the save files,
// is also kept on the device (saves.h).
namespace nand {
constexpr int32_t kInvalid = -101, kExists = -105, kMissing = -106;
constexpr int32_t kNotWritten = -117;  // "unknown": with -114, a failed chip, the game calls the save corrupted and offers to erase it
void clear();
bool keep_on_device(const std::string& folder, const std::string& where, std::string& err);
void changed(const std::string& path);    // was written to
int32_t closed(const std::string& path);  // nobody writes to it any more; 0 or an error
// A change to the player's save files reaches the device on a thread of its own.
uint32_t changes();   // how many there were
bool on_its_way();
void take_the_same_time();  // from now on none is on its way: two runs with the same input are the same (tools/headless.cpp)
bool settle();  // waits for it; false: the device has not taken it, and all is as before
void add(const std::string& path, std::vector<uint8_t> contents);  // with its folders
void add_folder(const std::string& path);
std::vector<uint8_t>* find(const std::string& path);  // a file
int32_t control(uint32_t command, uint32_t in, uint32_t out, uint32_t out_size);  // /dev/fs
int32_t control(uint32_t command, const std::vector<Vector>& in, const std::vector<Vector>& out);
std::vector<std::string> names();
// for save states (state.h): all but the player's saves, which stay as the device has them
std::vector<uint8_t> save_files();
uint32_t not_kept();   // how often a save file could not be written to the device; from any thread
uint64_t saves_key();  // of the names and contents of the player's save files
bool files_fit(const std::vector<uint8_t>& from);
void load_files(const std::vector<uint8_t>& from);
}  // namespace nand

}  // namespace console
