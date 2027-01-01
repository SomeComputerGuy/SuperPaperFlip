#pragma once
#include <pthread.h>
#include <signal.h>

#include <cstdlib>
#include <functional>
#include <utility>

namespace platform {

inline pthread_t deep_thread(std::function<void()> work) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
#ifdef __APPLE__
    pthread_attr_setstacksize(&attr, 8 << 20);
#endif
    auto* held = new std::function<void()>(std::move(work));
    pthread_t thread;
    if (pthread_create(&thread, &attr, [](void* p) -> void* {
#if !defined(_WIN32) && !defined(__ANDROID__)  // Android gives each thread one
            // where the crash handler runs when this thread has used up its stack
            alignas(16) char room[1 << 16];
            stack_t signals{};
            signals.ss_sp = room, signals.ss_size = sizeof room;
            sigaltstack(&signals, nullptr);
#endif
            auto* work = static_cast<std::function<void()>*>(p);
            (*work)();
            delete work;
            return nullptr;
        }, held) != 0) abort();
    pthread_attr_destroy(&attr);
    return thread;
}

}  // namespace platform
