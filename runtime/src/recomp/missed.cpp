#include "missed.h"

#include <cinttypes>
#include <cstdio>
#include <fstream>

namespace recomp {
namespace {
constexpr const char* kFunction = "function %" SCNx32;
Missed g_missed;
std::string g_file, g_program;

bool matches(const std::string& program) {
    std::string first;
    std::ifstream in(g_file);
    return std::getline(in, first) && first == "program " + program;
}
}  // namespace

void read_missed(const std::string& dir, const std::string& program) {
    g_file = dir + "/missed.txt";
    g_program = program;
    g_missed = Missed();
    if (!matches(program)) return;
    std::ifstream in(g_file);
    uint32_t at;
    for (std::string line; std::getline(in, line);)
        if (sscanf(line.c_str(), kFunction, &at) == 1) g_missed.functions.insert(at);
}

const Missed& missed() { return g_missed; }

std::string missed_key() {
    std::string key;
    char text[16];
    for (uint32_t a : g_missed.functions) snprintf(text, sizeof text, " %08X", a), key += text;
    return key.empty() ? key : "missed" + key + "\n";
}

bool note_function(uint32_t at, uint32_t from) {
    if (!g_missed.functions.insert(at).second) return false;
    char line[64];
    snprintf(line, sizeof line, "function %08X from %08X\n", at, from);
    std::ofstream out(g_file, std::ios::binary | (matches(g_program) ? std::ios::app : std::ios::trunc));
    if (!out.tellp()) out << "program " << g_program << "\n";
    out << line;
    return true;
}

}  // namespace recomp
