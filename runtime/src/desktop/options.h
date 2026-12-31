#pragma once
#include <string>

namespace desktop::options {

void load(const std::string& file);
bool empty();
int number(const std::string& name, int otherwise);
std::string word(const std::string& name, const std::string& otherwise = "");
void set(const std::string& name, const std::string& value);
void set(const std::string& name, int value);
void clear();  // all but the place of the player's copy
void apply_all();
void plain();     // until the end of the program: the game without our additions; what the player has chosen is kept
bool is_plain();

}  // namespace desktop::options
