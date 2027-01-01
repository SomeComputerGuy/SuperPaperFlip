// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstddef>

namespace exception_report {
inline thread_local char last[4096]{};
inline void record(const char* message) noexcept {
    size_t i = 0;
    if (!message) message = "unknown exception";
    for (; i < sizeof(last) - 1 && message[i]; ++i) last[i] = message[i];
    last[i] = 0;
    if (message[i]) {
        constexpr char tail[] = " [truncated]";
        for (size_t j = 0; j < sizeof(tail); ++j) last[sizeof(last) - sizeof(tail) + j] = tail[j];
    }
}
inline void note(int fd, void (*out)(int, const char*, size_t)) noexcept {
    if (!last[0]) return;
    constexpr char title[] = "\nLast reported runtime error on this thread (may have been caught):\n";
    out(fd, title, sizeof(title) - 1);
    size_t n = 0;
    while (n < sizeof(last) && last[n]) ++n;
    out(fd, last, n);
    out(fd, "\n", 1);
}
}
