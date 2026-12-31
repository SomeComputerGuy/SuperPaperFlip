#pragma once
#include <string>

namespace desktop::options {

void load(const std::string& file);
bool empty();
int number(const std::string& name, int otherwise);
std::string word(const std::string& name, const std::string& otherwise = "");
void set(const std::string& name, const std::string& value);
void set(const std::string& name, int value);
int in_use(const std::string& name, int otherwise);  // the same, but that of the plain game in safe mode
void be_plain();                                     // safe mode, until the program ends
bool is_plain();
void forget(const std::string& name);
void clear();  // all but the place of the player's copy
void apply_all();
// for a backup: all that is of use on another computer
bool copy_to(const std::string& file);
bool take(const std::string& file);

}  // namespace desktop::options
