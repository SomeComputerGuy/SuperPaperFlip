// What the analysis of the program did not find and the game then needed: functions without compiled code, which ran
// in the interpreter, and functions that access hardware registers, which ended the game. They are noted in missed.txt
// beside the compiled code, one line each, and the next start compiles them, the second kind so that each address is
// checked.
#pragma once
#include <cstdint>
#include <set>
#include <string>

namespace recomp {

struct Missed {
    std::set<uint32_t> functions, hardware;
};

// reads what earlier runs of this program (Source::id) noted in `dir`, and notes there from now on
void read_missed(const std::string& dir, const std::string& program);
const Missed& missed();
std::string missed_key();  // for the code cache key, "" without any

// notes the function at `at`, called from `from`; false: it is known already (game thread)
bool note_function(uint32_t at, uint32_t from);
// notes that the compiled function at `at` accessed this register (may be called by a signal handler)
void note_hardware(uint32_t at, uint32_t address);

}  // namespace recomp
