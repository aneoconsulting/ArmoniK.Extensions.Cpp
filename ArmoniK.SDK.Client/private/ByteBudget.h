#pragma once

#include "ThreadPool.h"
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace ArmoniK {
namespace Sdk {
namespace Client {
namespace Internal {

/**
 * @brief Bounds the total number of bytes admitted at once, blocking Acquire() until enough
 * capacity is free. Used to bound peak result-payload memory during WaitResults() independently
 * of thread_pool_'s size, and, with a capacity counted in handlers, as a counting semaphore that
 * bounds the result handlers running at once.
 */
class ByteBudget {
public:
  /**
   * @brief Construct a byte budget
   * @param capacity Maximum number of bytes that may be reserved at once. <= 0 disables the
   * budget: Acquire()/Release() become no-ops.
   */
  explicit ByteBudget(std::int64_t capacity) : capacity_(capacity), used_(0) {}

  ByteBudget(const ByteBudget &) = delete;
  ByteBudget &operator=(const ByteBudget &) = delete;

  /**
   * @brief Reserve `bytes` from the budget, blocking until there is room.
   * @param bytes Number of bytes to reserve. <= 0 is a no-op.
   * @return true if this single request alone exceeds the whole budget and was admitted anyway
   * because nothing else was reserved to drain first (callers can use this to warn), false
   * otherwise.
   * @note On a thread-pool thread, the thread gives up its pool slot while it waits (see
   * ThreadPool::BlockingScope).
   * @throw std::runtime_error on a thread-pool thread, if the pool already has its maximum number of
   * blocked threads; std::system_error if no thread can be started for a queued task
   */
  bool Acquire(std::int64_t bytes) {
    if (capacity_ <= 0 || bytes <= 0) {
      return false;
    }

    bool oversized = false;
    // Waiting may take a while if the budget is held by other thread-pool work: leave the pool slot
    // meanwhile, so that this work can run and release it.
    ThreadPool::BlockingWait(mutex_, cv_, [&]() -> bool {
      if (used_ == 0 && bytes > capacity_) {
        // Nothing else reserved and this single request alone exceeds the budget: waiting
        // further would block forever without ever freeing room. Let it through instead.
        oversized = true;
      } else if (used_ + bytes > capacity_) {
        return false;
      }
      used_ += bytes;
      return true;
    });
    return oversized;
  }

  /**
   * @brief Release `bytes` previously reserved via Acquire().
   * @param bytes Number of bytes to release. <= 0 is a no-op.
   */
  void Release(std::int64_t bytes) {
    if (capacity_ <= 0 || bytes <= 0) {
      return;
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      used_ -= bytes;
    }
    cv_.notify_all();
  }

  /**
   * @brief The configured capacity, in bytes. <= 0 means the budget is disabled.
   */
  [[nodiscard]] std::int64_t capacity() const { return capacity_; }

private:
  std::int64_t capacity_;
  std::int64_t used_;
  std::mutex mutex_;
  std::condition_variable cv_;
};

/**
 * @brief Owns bytes reserved from a ByteBudget with Acquire(), and releases them on destruction
 */
class ByteBudgetReservation {
public:
  /**
   * @brief Takes ownership of bytes already reserved from budget
   */
  ByteBudgetReservation(ByteBudget &budget, std::int64_t bytes) : budget_(&budget), bytes_(bytes) {}
  ByteBudgetReservation(ByteBudgetReservation &&other) noexcept : budget_(other.budget_), bytes_(other.bytes_) {
    other.budget_ = nullptr;
  }
  ByteBudgetReservation(const ByteBudgetReservation &) = delete;
  ByteBudgetReservation &operator=(const ByteBudgetReservation &) = delete;
  ByteBudgetReservation &operator=(ByteBudgetReservation &&) = delete;
  ~ByteBudgetReservation() {
    if (budget_ != nullptr) {
      budget_->Release(bytes_);
    }
  }

private:
  ByteBudget *budget_;
  std::int64_t bytes_;
};

} // namespace Internal
} // namespace Client
} // namespace Sdk
} // namespace ArmoniK
