#include "util/FramePacer.h"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#if defined(_WIN32)
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#else
#include <time.h>
#endif

namespace it {

FramePacer::~FramePacer() {
#if defined(_WIN32)
    if (hiResTimer_) CloseHandle(static_cast<HANDLE>(hiResTimer_));
    hiResTimer_ = nullptr;
#endif
}

int FramePacer::configure(int capHz, double refreshHz) {
    limit_ = false;
    next_ = 0;
    if (refreshHz <= 0) refreshHz = 60.0;
    char buf[128];
    if (capHz <= 0) {
        targetHz_ = 0.0;
        desc_ = "unlocked (vsync off)";
        return 0;
    }
    const int n = std::max(1, static_cast<int>(std::lround(refreshHz / capHz)));
    const double viaVsync = refreshHz / n;
    if (capHz >= refreshHz * 0.97 || std::abs(viaVsync - capHz) <= capHz * 0.03) {
        targetHz_ = std::min<double>(capHz, viaVsync);
        std::snprintf(buf, sizeof(buf), "%.0f fps (vsync, interval %d @ %.0f Hz)", targetHz_, n, refreshHz);
        desc_ = buf;
        return capHz >= refreshHz * 0.97 ? 1 : n;
    }
    limit_ = true;
    targetHz_ = capHz;
    period_ = 1.0 / capHz;
#if defined(_WIN32)
    if (!hiResTimer_) {
        hiResTimer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                             TIMER_MODIFY_STATE | SYNCHRONIZE);
    }
#endif
    std::snprintf(buf, sizeof(buf), "%d fps (vsync + limiter @ %.0f Hz; best with VRR)", capHz, refreshHz);
    desc_ = buf;
    return 1;
}

void FramePacer::beforeSwap() {
    if (!limit_) return;
    const uint64_t freq = SDL_GetPerformanceFrequency();
    const uint64_t periodTicks = static_cast<uint64_t>(period_ * static_cast<double>(freq));
    uint64_t now = SDL_GetPerformanceCounter();
    if (next_ == 0 || now > next_ + periodTicks) next_ = now;  // first frame, or we fell far behind
#if defined(_WIN32)
    if (hiResTimer_) {
        // High-res timer wakes within ~0.5 ms: sleep until 0.6 ms before the target slot, then spin.
        const uint64_t spinTicks = freq * 6 / 10000;
        if (now + spinTicks < next_) {
            const uint64_t waitTicks = next_ - now - spinTicks;
            const int64_t wait100ns = -static_cast<int64_t>((waitTicks * 10000000ull) / freq);
            if (wait100ns < 0) {
                LARGE_INTEGER due;
                due.QuadPart = wait100ns;
                if (SetWaitableTimer(static_cast<HANDLE>(hiResTimer_), &due, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(static_cast<HANDLE>(hiResTimer_), INFINITE);
            }
            now = SDL_GetPerformanceCounter();
        }
    } else {
        const uint64_t spinTicks = freq * 15 / 10000;
        while (now + spinTicks < next_) {
            SDL_Delay(1);
            now = SDL_GetPerformanceCounter();
        }
    }
#else
    const uint64_t spinTicks = freq * 4 / 10000;
    if (now + spinTicks < next_) {
        const uint64_t waitNs = ((next_ - now - spinTicks) * 1000000000ull) / freq;
        struct timespec ts{static_cast<time_t>(waitNs / 1000000000ull), static_cast<long>(waitNs % 1000000000ull)};
        nanosleep(&ts, nullptr);
        now = SDL_GetPerformanceCounter();
    }
#endif
    while (now < next_) now = SDL_GetPerformanceCounter();
    next_ += periodTicks;
}

}  // namespace it
