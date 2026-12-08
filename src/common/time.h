/**
 * @file time.h
 * @brief Wall-clock time helpers.
 */

#pragma once

#include <cstdint>

namespace bhoaneyes::common {

/**
 * @brief Returns the current wall-clock time as Unix nanoseconds.
 */
int64_t NowNs();

/**
 * @brief Returns the current wall-clock time as Unix milliseconds.
 */
int64_t NowMs();

} // namespace bhoaneyes::common
