// fastlog - lock-free single-producer/single-consumer byte ring buffer.
//
// Variable-length records, no allocation, no locks. The producer reserves space,
// writes the record in place, then publishes it with ONE release store. The
// consumer observes it with ONE acquire load.
// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

namespace fastlog {

inline constexpr std::size_t kCacheLine = 64;

class SpscByteQueue {
public:
    explicit SpscByteQueue(std::size_t capacity_bytes)
        : cap_(round_up_pow2(capacity_bytes < 64 ? 64 : capacity_bytes)),
          mask_(cap_ - 1),
          buf_(static_cast<std::byte*>(::operator new(cap_, std::align_val_t{kCacheLine}))) {}

    ~SpscByteQueue() { ::operator delete(buf_, std::align_val_t{kCacheLine}); }

    SpscByteQueue(const SpscByteQueue&) = delete;
    SpscByteQueue& operator=(const SpscByteQueue&) = delete;

    std::size_t capacity() const noexcept { return cap_; }

    // ---------------- producer side (exactly one thread) ----------------

    // Returns a pointer to `n` writable bytes (8-byte aligned), or nullptr if full.
    // Must be followed by commit() before the next try_reserve().
    std::byte* try_reserve(std::size_t n) noexcept {
        const std::size_t total = align8(n + kHdr);
        const std::size_t head = head_.load(std::memory_order_relaxed);
        std::size_t idx = head & mask_;
        const std::size_t to_end = cap_ - idx;

        std::size_t need = total;
        bool wrap = false;
        if (to_end < total) {  // record would straddle the end: pad to the end, restart at 0
            need = to_end + total;
            wrap = true;
        }
        if (need > cap_) return nullptr;

        if (cap_ - (head - tail_cache_) < need) {
            tail_cache_ = tail_.load(std::memory_order_acquire);  // refresh only when it looks full
            if (cap_ - (head - tail_cache_) < need) return nullptr;
        }

        std::size_t pos = head;
        if (wrap) {
            write_len(idx, kPad);
            pos += to_end;
            idx = 0;
        }
        write_len(idx, static_cast<std::uint32_t>(n));
        pending_head_ = pos + total;
        return buf_ + idx + kHdr;
    }

    // Publish the reserved record to the consumer.
    void commit() noexcept { head_.store(pending_head_, std::memory_order_release); }

    // ---------------- consumer side (exactly one thread) ----------------

    // Returns pointer to the next record's payload (and its size), or nullptr if empty.
    const std::byte* peek(std::uint32_t& n) noexcept {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail == head_cache_) {
            head_cache_ = head_.load(std::memory_order_acquire);
            if (tail == head_cache_) return nullptr;
        }
        std::size_t idx = tail & mask_;
        std::uint32_t len = read_len(idx);
        if (len == kPad) {  // skip padding at the end of the buffer
            tail_.store(tail + (cap_ - idx), std::memory_order_release);
            idx = 0;
            len = read_len(0);
        }
        n = len;
        return buf_ + idx + kHdr;
    }

    // Release the record returned by the last peek().
    void pop(std::uint32_t n) noexcept {
        tail_.store(tail_.load(std::memory_order_relaxed) + align8(n + kHdr),
                    std::memory_order_release);
    }

private:
    static constexpr std::size_t kHdr = 8;  // [u32 len][u32 reserved]
    static constexpr std::uint32_t kPad = 0xFFFFFFFFu;

    static constexpr std::size_t align8(std::size_t v) noexcept { return (v + 7) & ~std::size_t{7}; }
    static constexpr std::size_t round_up_pow2(std::size_t v) noexcept {
        std::size_t p = 1;
        while (p < v) p <<= 1;
        return p;
    }
    void write_len(std::size_t idx, std::uint32_t v) noexcept { std::memcpy(buf_ + idx, &v, 4); }
    std::uint32_t read_len(std::size_t idx) const noexcept {
        std::uint32_t v;
        std::memcpy(&v, buf_ + idx, 4);
        return v;
    }

    const std::size_t cap_;
    const std::size_t mask_;
    std::byte* const buf_;

    // Producer-owned and consumer-owned state live on separate cache lines,
    // so the two threads never false-share.
    alignas(kCacheLine) std::atomic<std::size_t> head_{0};  // written by producer
    std::size_t pending_head_{0};                            // producer-private
    std::size_t tail_cache_{0};                              // producer-private cache of tail_
    alignas(kCacheLine) std::atomic<std::size_t> tail_{0};  // written by consumer
    std::size_t head_cache_{0};                              // consumer-private cache of head_
};

}  // namespace fastlog
