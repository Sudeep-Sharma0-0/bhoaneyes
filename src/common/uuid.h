/**
 * @file uuid.h
 * @brief UUID generation and validation.
 */

#pragma once

#include <string>

namespace bhoaneyes::common {

/**
 * @brief Generates a random UUIDv4.
 * @return Lowercase UUID string in canonical 8-4-4-4-12 form.
 */
std::string GenerateUuidV4();

/**
 * @brief Generates a time-ordered UUIDv7.
 *
 * The first 48 bits contain the current Unix millisecond timestamp, so values
 * sort approximately chronologically.
 *
 * @return Lowercase UUID string in canonical 8-4-4-4-12 form.
 */
std::string GenerateUuidV7();

/**
 * @brief Checks whether a string is a well-formed UUID.
 */
bool IsValidUuid(const std::string& value);

/**
 * @brief Checks whether a string is a well-formed UUIDv7.
 */
bool IsUuidV7(const std::string& value);

} // namespace bhoaneyes::common
