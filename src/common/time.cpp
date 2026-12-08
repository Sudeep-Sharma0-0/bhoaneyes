/**
 * @file time.cpp
 * @brief Implementation of wall-clock time helpers.
 */

#include "common/time.h"

#include <chrono>

namespace bhoaneyes::common {

int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

} // namespace bhoaneyes::common
