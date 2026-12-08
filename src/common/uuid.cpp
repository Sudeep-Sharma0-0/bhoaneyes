/**
 * @file uuid.cpp
 * @brief Implementation of UUID generation and validation.
 */

#include "common/uuid.h"

#include "common/time.h"

#include <openssl/rand.h>

#include <array>
#include <cctype>
#include <cstdint>

namespace bhoaneyes::common {
namespace {

std::array<uint8_t, 16> RandomBytes() {
  std::array<uint8_t, 16> bytes{};
  if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
    return {};
  }
  return bytes;
}

std::string Format(const std::array<uint8_t, 16>& b) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  out.reserve(36);
  for (size_t i = 0; i < b.size(); ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) out.push_back('-');
    out.push_back(kDigits[(b[i] >> 4) & 0x0f]);
    out.push_back(kDigits[b[i] & 0x0f]);
  }
  return out;
}

int HexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool Parse(const std::string& value, std::array<uint8_t, 16>* out) {
  if (out == nullptr || value.size() != 36) return false;
  size_t index = 0;
  for (size_t i = 0; i < value.size();) {
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (value[i] != '-') return false;
      ++i;
      continue;
    }
    if (index >= out->size()) return false;
    const int high = HexValue(value[i]);
    const int low = HexValue(value[i + 1]);
    if (high < 0 || low < 0) return false;
    (*out)[index++] = static_cast<uint8_t>((high << 4) | low);
    i += 2;
  }
  return index == out->size();
}

} // namespace

std::string GenerateUuidV4() {
  auto bytes = RandomBytes();
  bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0f) | 0x40);
  bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3f) | 0x80);
  return Format(bytes);
}

std::string GenerateUuidV7() {
  auto bytes = RandomBytes();

  const uint64_t ms = static_cast<uint64_t>(NowMs());
  bytes[0] = static_cast<uint8_t>((ms >> 40) & 0xff);
  bytes[1] = static_cast<uint8_t>((ms >> 32) & 0xff);
  bytes[2] = static_cast<uint8_t>((ms >> 24) & 0xff);
  bytes[3] = static_cast<uint8_t>((ms >> 16) & 0xff);
  bytes[4] = static_cast<uint8_t>((ms >> 8) & 0xff);
  bytes[5] = static_cast<uint8_t>(ms & 0xff);

  bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0f) | 0x70);
  bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3f) | 0x80);
  return Format(bytes);
}

bool IsValidUuid(const std::string& value) {
  std::array<uint8_t, 16> parsed{};
  return Parse(value, &parsed);
}

bool IsUuidV7(const std::string& value) {
  std::array<uint8_t, 16> parsed{};
  if (!Parse(value, &parsed)) return false;
  return (parsed[6] & 0xf0) == 0x70;
}

} // namespace bhoaneyes::common
