/**
 * @file hex.cpp
 * @brief Implementation of hexadecimal helpers.
 */

#include "common/hex.h"

#include <openssl/rand.h>

namespace bhoaneyes::common {
namespace {

int HexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

} // namespace

std::string HexEncode(const uint8_t* data, size_t size) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  out.resize(size * 2);
  for (size_t i = 0; i < size; ++i) {
    out[i * 2] = kDigits[(data[i] >> 4) & 0x0f];
    out[i * 2 + 1] = kDigits[data[i] & 0x0f];
  }
  return out;
}

std::string HexEncode(const std::vector<uint8_t>& bytes) {
  return HexEncode(bytes.data(), bytes.size());
}

bool HexDecode(const std::string& text, std::vector<uint8_t>* bytes) {
  if (bytes == nullptr || text.size() % 2 != 0) return false;
  bytes->clear();
  bytes->reserve(text.size() / 2);
  for (size_t i = 0; i < text.size(); i += 2) {
    const int high = HexValue(text[i]);
    const int low = HexValue(text[i + 1]);
    if (high < 0 || low < 0) return false;
    bytes->push_back(static_cast<uint8_t>((high << 4) | low));
  }
  return true;
}

std::string RandomHex(size_t byte_count) {
  std::vector<uint8_t> bytes(byte_count);
  if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
    return {};
  }
  return HexEncode(bytes);
}

} // namespace bhoaneyes::common
