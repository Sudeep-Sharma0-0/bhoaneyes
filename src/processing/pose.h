/**
 * @file pose.h
 * @brief Single-person pose types produced by the detector.
 */

#pragma once

#include <cstdint>
#include <vector>

namespace bhoaneyes::processing {

/**
 * @brief One detected joint.
 *
 * Candidates are decoded in model-input normalised `[0,1]` space. Before a
 * `PoseFrame` is returned, the detector removes letterbox padding and
 * projects the points onto the target canvas, also as `[0,1]` fractions.
 */
struct Keypoint {
  uint32_t joint_id = 0;
  float x = 0.0f;
  float y = 0.0f;
  float confidence = 0.0f;
};

/**
 * @brief Detection result for one frame.
 *
 * The pipeline keeps at most one person; `detected == false` means no person
 * passed the confidence threshold and `keypoints` is empty.
 */
struct PoseFrame {
  uint64_t frame_seq = 0;
  int64_t capture_ts_ns = 0;
  bool detected = false;
  float bbox_confidence = 0.0f;
  std::vector<Keypoint> keypoints;
};

} // namespace bhoaneyes::processing
