#pragma once
#include <chrono>
#include <map>
#include <string>

namespace desktop::options {

void use_own(const std::string& file, const std::string& before);  // settings_file.h
void load(const std::string& file);
bool empty();
int number(const std::string& name, int otherwise);
std::string word(const std::string& name, const std::string& otherwise = "");
bool set(const std::string& name, const std::string& value);  // false: it is in use, but could not be written. Most are written a little later (settings_file.h)
bool set(const std::string& name, int value);
int in_use(const std::string& name, int otherwise);  // the same, but that of the plain game in safe mode
void be_plain();                                     // safe mode, until the program ends
bool is_plain();
void forget(const std::string& name);
std::map<std::string, std::string> all_of(const std::string& start);  // whose names start so
void reset(std::chrono::milliseconds patience);  // at the start, ordered by "reset_settings": all but the place of the player's copy
bool written(std::chrono::milliseconds patience);    // waits so long at most. false: they could not be written, or not yet
void apply_all();
// for a backup: all that is of use on another computer
bool copy_to(const std::string& file);
bool take(const std::string& file);  // any thread; it waits for the file
bool exchanged();  // all of them, by reset() or take(), since the start

}  // namespace desktop::options
