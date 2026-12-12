/**
 * @file canonical.cpp
 * @brief Implementation of deterministic signature encodings.
 */

#include "common/canonical.h"

#include <cstring>

namespace bhoaneyes::common {
namespace {

constexpr char kConnectDomain[] = "SKELETON-CONNECT-V1";
constexpr char kBatchDomain[] = "SKELETON-BATCH-V1";

void AppendU8(std::string *out, uint8_t value) {
  out->push_back(static_cast<char>(value));
}

void AppendU32(std::string *out, uint32_t value) {
  for (int i = 0; i < 4; ++i) {
    out->push_back(static_cast<char>((value >> (i * 8)) & 0xff));
  }
}

void AppendU64(std::string *out, uint64_t value) {
  for (int i = 0; i < 8; ++i) {
    out->push_back(static_cast<char>((value >> (i * 8)) & 0xff));
  }
}

void AppendI64(std::string *out, int64_t value) {
  AppendU64(out, static_cast<uint64_t>(value));
}

void AppendFloat(std::string *out, float value) {
  uint32_t bits = 0;
  static_assert(sizeof(bits) == sizeof(value), "float must be 32-bit");
  std::memcpy(&bits, &value, sizeof(bits));
  AppendU32(out, bits);
}

void AppendBytes(std::string *out, const std::string &value) {
  AppendU32(out, static_cast<uint32_t>(value.size()));
  out->append(value);
}

} // namespace

std::string ConnectSigningPayload(const std::string &device_id,
                                  int64_t timestamp_ms,
                                  const std::string &nonce) {
  std::string out;
  out.reserve(64 + device_id.size() + nonce.size());
  out.append(kConnectDomain);
  out.push_back('|');
  out.append(device_id);
  out.push_back('|');
  out.append(std::to_string(timestamp_ms));
  out.push_back('|');
  out.append(nonce);
  return out;
}

std::string BatchSigningBytes(const skeleton::telemetry::SkeletonBatch &batch) {
  std::string out;
  AppendBytes(&out, kBatchDomain);

  AppendBytes(&out, batch.batch_id());
  AppendBytes(&out, batch.device_id());
  AppendBytes(&out, batch.session_id());
  AppendU64(&out, batch.batch_seq());
  AppendI64(&out, batch.window_start_ts_ns());
  AppendI64(&out, batch.window_end_ts_ns());

  const auto &transform = batch.coord_transform();
  AppendU32(&out, transform.norm_width());
  AppendU32(&out, transform.norm_height());
  AppendU32(&out, transform.target_width());
  AppendU32(&out, transform.target_height());
  AppendU8(&out, transform.letterboxed() ? 1 : 0);

  AppendU32(&out, static_cast<uint32_t>(batch.frames_size()));
  for (const auto &frame : batch.frames()) {
    AppendU64(&out, frame.frame_seq());
    AppendI64(&out, frame.capture_ts_ns());
    AppendFloat(&out, frame.bbox_confidence());
    AppendU32(&out, static_cast<uint32_t>(frame.keypoints_size()));
    for (const auto &keypoint : frame.keypoints()) {
      AppendU32(&out, keypoint.joint_id());
      AppendFloat(&out, keypoint.x());
      AppendFloat(&out, keypoint.y());
      AppendFloat(&out, keypoint.confidence());
    }
  }
  return out;
}

} // namespace bhoaneyes::common
