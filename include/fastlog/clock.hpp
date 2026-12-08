// fastlog - cheap timestamps. The hot path reads the CPU timestamp counter (~5-10ns);
// conversion to wall-clock time happens on the backend thread.
// SPDX-License-Identifier: MIT
#pragma once
#include <chrono>
#include <cstdint>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#  if defined(_MSC_VER)
#    include <intrin.h>
#  else
#    include <x86intrin.h>
#  endif
#  define FASTLOG_HAS_TSC 1
#endif

namespace fastlog {

inline std::uint64_t now_ticks() noexcept {
#ifdef FASTLOG_HAS_TSC
    return __rdtsc();
#else
    return static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

inline void cpu_relax() noexcept {
#ifdef FASTLOG_HAS_TSC
    _mm_pause();
#endif
}

// Converts ticks -> wall-clock nanoseconds since the Unix epoch. Used by the backend only.
class TickClock {
public:
    TickClock() {
        using namespace std::chrono;
        tick0_ = now_ticks();
        steady0_ = steady_ns();
        wall0_ = duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count();
#ifdef FASTLOG_HAS_TSC
        // quick initial calibration (~5ms), refined continuously by refine()
        while (steady_ns() - steady0_ < 5'000'000) {}
        ns_per_tick_ = double(steady_ns() - steady0_) / double(now_ticks() - tick0_);
#endif
    }

    // Improve the estimate as more time elapses (cheap; call every loop iteration).
    void refine() noexcept {
#ifdef FASTLOG_HAS_TSC
        const std::int64_t dt = steady_ns() - steady0_;
        if (dt > 50'000'000) ns_per_tick_ = double(dt) / double(now_ticks() - tick0_);
#endif
    }

    std::int64_t to_wall_ns(std::uint64_t ticks) const noexcept {
        return wall0_ + static_cast<std::int64_t>(double(std::int64_t(ticks - tick0_)) * ns_per_tick_);
    }
    double ns_per_tick() const noexcept { return ns_per_tick_; }

private:
    static std::int64_t steady_ns() noexcept {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    std::uint64_t tick0_{};
    std::int64_t steady0_{}, wall0_{};
    double ns_per_tick_{1.0};
};

}  // namespace fastlog
