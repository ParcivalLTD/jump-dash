#pragma once

#include <atomic>
#include <cstdint>
#include <type_traits>

namespace jd {

// Single-slot seqlock mailbox for exactly one producer and one consumer.
//
// The game loop must never block on the camera thread, so the handoff is a
// generation counter rather than a mutex: the producer bumps the counter to an
// odd value while writing and to the next even value when the payload is stable.
// The consumer reads the counter, copies, and re-reads; a changed counter means
// it raced the writer and the read is simply discarded. A discarded read costs
// nothing because a newer value is by definition already on its way.
//
// Latest-wins is deliberate. An undelivered jump signal that has been superseded
// is stale by definition, and the game would rather act on the newest estimate
// than work through a backlog.
//
// Note on the memory model: the payload copy in consume() races with publish()
// by the letter of the standard. That is inherent to every seqlock, and it is
// the pattern the spec calls for. It is made safe in practice by requiring a
// trivially copyable payload (so the copy is a plain memcpy with no destructors
// or pointer chasing) and by the acquire/release fences that bracket it, and it
// is made safe in fact by the counter recheck, which discards any torn read.
#if defined(_MSC_VER)
#pragma warning(push)
// C4324: "structure was padded due to alignment specifier". That padding is the
// entire point here — it is what keeps the counter off the payload's cache line.
#pragma warning(disable : 4324)
#endif

template <typename T>
class Mailbox {
  static_assert(std::is_trivially_copyable<T>::value,
                "Mailbox payloads are copied while a writer may be running; they "
                "must be trivially copyable");

 public:
  void publish(const T& value) {
    const uint32_t start = seq_.load(std::memory_order_relaxed);
    seq_.store(start + 1, std::memory_order_relaxed);  // odd: write in progress
    std::atomic_thread_fence(std::memory_order_release);
    value_ = value;
    std::atomic_thread_fence(std::memory_order_release);
    seq_.store(start + 2, std::memory_order_relaxed);  // even: stable again
  }

  // Fills `out` and returns true only when a value newer than the last accepted
  // one is available. Never blocks and never allocates.
  bool consume(T* out) {
    const uint32_t before = seq_.load(std::memory_order_acquire);
    if ((before & 1u) != 0u) return false;   // writer is mid-update
    if (before == last_seen_) return false;  // nothing new since last time

    T scratch = value_;
    std::atomic_thread_fence(std::memory_order_acquire);
    if (seq_.load(std::memory_order_relaxed) != before) return false;  // torn read

    last_seen_ = before;
    *out = scratch;
    return true;
  }

  // Total publishes so far. Comparing against the number of accepted consumes
  // tells you how many signals were superseded before the game could act.
  uint64_t published() const { return seq_.load(std::memory_order_acquire) / 2; }

 private:
  // Keep the counter and the payload apart so the producer's payload writes do
  // not invalidate the consumer's cache line for the counter on every publish.
  alignas(64) std::atomic<uint32_t> seq_{0};
  alignas(64) T value_{};
  alignas(64) uint32_t last_seen_ = 0;  // consumer-private
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

}  // namespace jd
