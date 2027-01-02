// SPDX-License-Identifier: MPL-2.0
// The game's save files on the device: a folder with the files as the console has them (wiimario00 to 03, banner.bin).
// A file changes in one step: at any moment, also when the program is ended or the power fails, it is the one before or
// the new one. The ones before are kept in the folder "backups" as <name>.<number>, the highest number being the
// latest: the last kBackups, and for good each with over an hour more play than the file after it. Once its time is up such
// a one is called <name>.<number>.kept.
#pragma once
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace console::saves {

constexpr uint32_t kBackups = 10;  // for each file

// false: the folder cannot be made or read
bool read(const std::string& folder, std::map<std::string, std::vector<uint8_t>>& files, std::string& err, bool (*ours)(const std::string& name) = nullptr);
// Both return false when the device may not have the change. Mostly the file is the one before then, but a change whose last
// step failed, the flush of its folder, is there and may be gone after a power cut.
bool write(const std::string& folder, const std::string& name, const std::vector<uint8_t>& contents);
bool remove(const std::string& folder, const std::string& name);  // the last one stays as a backup

// The last step for any file that changes in one step: `f` was written as `part` and takes the place of `path` when it
// was `written` whole and the device has it. Closes it. false: as for write(), and `part` is gone.
bool put_in_place(FILE* f, bool written, const std::string& part, const std::string& path);

bool read_file(const std::string& path, std::vector<uint8_t>& to);
bool write_file(const std::string& path, const std::vector<uint8_t>& contents);  // in one step, too, but without a backup
bool on_device(int file);  // waits until the device has it, not only the system
bool write_folder(const std::string& folder);  // new names in it last from then on
bool rename_over(const std::string& from, const std::string& to);  // `to` may be there
bool rename_for_good(const std::string& from, const std::string& to);  // a file or a folder; true: also after a power cut

}  // namespace console::saves
