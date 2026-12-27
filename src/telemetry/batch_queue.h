/*
 * @file batch_queue.h
 * @brief Bounded drop-oldest produce-consumer queue for outgoing batches
 */

#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>

namespace bhoaneyes::telemetry {
template <typename T> class BatchQueue {
public:
  explicit BatchQueue(std::size_t capacity = 6)
      : capacity_(std::max<std::size_t>(1, capacity)){};
  BatchQueue(const BatchQueue &) = delete;
  BatchQueue &operator=(const BatchQueue &) = delete;

  /**
   * @brief Enqueues an item, dropping the oldest item if at capacity.
   * @param item Item to move into the queue.
   * @param dropped_oldest Optional output flag set to true if an older item
   *        was evicted to make room.
   * @return `false` if the queue is already closed, `true` otherwise.
   */
  bool Push(T item, bool *dropped_oldest = nullptr) {
    if (dropped_oldest != nullptr)
      *dropped_oldest = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (closed_)
        return false;
      if (queue_.size() >= capacity_) {
        queue_.pop_front();
        ++dropped_;
        if (dropped_oldest != nullptr)
          *dropped_oldest = true;
      }
      queue_.push_back(std::move(item));
    }
    cv_.notify_one();
    return true;
  }

  /**
   * @brief Blocks until an item is available or the queue is closed and empty.
   * @param out Receives the front item.
   * @return `true` if an item was popped, `false` when closed and drained.
   */
  bool Pop(T *out) {
    if (out == nullptr)
      return false;
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [&] { return closed_ || !queue_.empty(); });

    if (queue_.empty())
      return false;
    *out = std::move(queue_.front());
    queue_.pop_front();
    return true;
  }

  /** @brief Marks the queue closed and wakes any waiting consumer. */
  void Close() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      closed_ = true;
    }
    cv_.notify_all();
  }

  size_t size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
  }

  size_t dropped() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dropped_;
  }

  size_t capacity() const { return capacity_; }

private:
  const std::size_t capacity_;
  mutable std::mutex mutex_;
  bool closed_ = false;
  std::deque<T> queue_;
  std::size_t dropped_ = 0;
  std::condition_variable cv_;
};
} // namespace bhoaneyes::telemetry
