/**
 * @file hex.h
 * @brief Hexadecimal encoding and decoding helpers.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bhoaneyes::common {

/**
 * @brief Encodes raw bytes as lowercase hexadecimal.
 * @param data Pointer to the first byte.
 * @param size Number of bytes to encode.
 * @return Hex string of length `2 * size`.
 */
std::string HexEncode(const uint8_t* data, size_t size);

/**
 * @brief Encodes a byte vector as lowercase hexadecimal.
 * @param bytes Bytes to encode.
 * @return Hex string of length `2 * bytes.size()`.
 */
std::string HexEncode(const std::vector<uint8_t>& bytes);

/**
 * @brief Decodes a hexadecimal string.
 * @param text Input hex string; must have an even number of characters.
 * @param bytes Receives the decoded bytes.
 * @return `true` on success, `false` on invalid input.
 */
bool HexDecode(const std::string& text, std::vector<uint8_t>* bytes);

/**
 * @brief Generates cryptographically random bytes and returns them as hex.
 * @param byte_count Number of random bytes to generate.
 * @return Lowercase hex string, or an empty string if the RNG fails.
 */
std::string RandomHex(size_t byte_count);

} // namespace bhoaneyes::common
