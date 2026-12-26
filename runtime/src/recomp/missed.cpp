#include "missed.h"

#include <fcntl.h>
#include <unistd.h>

#include <cinttypes>
#include <cstdio>
#include <fstream>

#ifndef O_BINARY
#define O_BINARY 0
#endif

namespace recomp {
namespace {
const struct { const char* program; std::set<uint32_t> functions; } kKnown[] = {
#include "known_functions.inc"
};

Missed g_missed;
std::string g_file, g_first;
bool g_valid = false;  // the file belongs to this program

void add_line(const char* line, int size) {
    const int f = open(g_file.c_str(), O_WRONLY | O_CREAT | O_BINARY | (g_valid ? O_APPEND : O_TRUNC), 0644);
    if (f < 0) return;
    if (!g_valid) g_valid = write(f, g_first.data(), g_first.size()) == (ssize_t)g_first.size();
    if (write(f, line, size) != size) g_valid = false;
    close(f);
}
}  // namespace

void read_missed(const std::string& dir, const std::string& program) {
    g_file = dir + "/missed.txt";
    g_first = "program " + program + "\n";
    g_missed = Missed();
    for (const auto& k : kKnown)
        if (program == k.program) g_missed.functions = k.functions;
    std::ifstream in(g_file, std::ios::binary);
    std::string line;
    g_valid = std::getline(in, line) && line + "\n" == g_first;
    if (!g_valid) return;
    uint32_t at;
    while (std::getline(in, line)) {
        if (sscanf(line.c_str(), "function %" SCNx32, &at) == 1) g_missed.functions.insert(at);
        if (sscanf(line.c_str(), "hardware %" SCNx32, &at) == 1) g_missed.hardware.insert(at);
    }
}

const Missed& missed() { return g_missed; }

std::string missed_key() {
    std::string key;
    char text[16];
    for (uint32_t a : g_missed.functions) snprintf(text, sizeof text, " %08X", a), key += text;
    for (uint32_t a : g_missed.hardware) snprintf(text, sizeof text, " h%08X", a), key += text;
    return key.empty() ? key : "missed" + key + "\n";
}

bool note_function(uint32_t at, uint32_t from) {
    if (!g_missed.functions.insert(at).second) return false;
    char line[64];
    add_line(line, snprintf(line, sizeof line, "function %08X from %08X\n", at, from));
    return true;
}

void note_hardware(uint32_t at, uint32_t address) {
    char line[64];
    add_line(line, snprintf(line, sizeof line, "hardware %08X at %08X\n", at, address));
}

}  // namespace recomp
