/**
 * @file batch_builder.h
 * @brief Window single-person keypoint frames into signed-ready batches.
 */

#pragma once

#include "skeleton_telemetry.pb.h"

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace bhoaneyes::telemetry {

/** @brief One COCO-17 joint in target-normalised coordinates. */
struct Keypoint {
  uint32_t joint_id = 0;
  float x = 0.0f;          ///< Normalised [0,1] relative to the target canvas.
  float y = 0.0f;          ///< Normalised [0,1] relative to the target canvas.
  float confidence = 0.0f; ///< Joint confidence in [0,1].
};

/**
 * @brief One source frame with at most one detected person.
 *
 * An empty `keypoints` vector together with `bbox_confidence == 0` represents
 * a frame where no person was detected.
 */
struct Frame {
  uint64_t frame_seq = 0;
  int64_t capture_ts_ns = 0;
  float bbox_confidence = 0.0f;
  std::vector<Keypoint> keypoints;
};

/** @brief Batch windowing and coordinate metadata. */
struct BatchConfig {
  std::string device_id;
  uint32_t norm_width = 640;
  uint32_t norm_height = 640;
  uint32_t target_width = 1920;
  uint32_t target_height = 1080;
  bool letterboxed = true;
  size_t max_frames = 30; ///< Hard frame limit per batch.
  size_t stride_frames = 0;
  int64_t max_window_ns = 1'000'000'000; ///< Soft duration limit per batch.
};

/**
 * @brief Accumulates frames and emits completed `SkeletonBatch` messages.
 *
 * A window closes when either `max_frames` is reached or the span from the
 * first frame reaches `max_window_ns`; the triggering frame is included.
 *
 * This class is not thread-safe. Callers must serialise access.
 */
class BatchBuilder {
public:
  explicit BatchBuilder(BatchConfig config);

  /** @brief Sets the session id stamped onto subsequent batches. */
  void SetSessionId(std::string session_id);

  /**
   * @brief Adds one frame to the open window.
   * @param frame Frame to append.
   * @param completed Receives the batch when the window closes.
   * @param error Receives a message on validation failure.
   * @return `true` when `completed` was filled; `false` while the window
   *         remains open or when validation fails.
   */
  bool AddFrame(const Frame &frame,
                skeleton::telemetry::SkeletonBatch *completed,
                std::string *error);

  /**
   * @brief Closes the open window, if any.
   * @param completed Receives the final batch.
   * @param error Receives a message on failure.
   * @return `true` when a batch was produced.
   */
  bool Flush(skeleton::telemetry::SkeletonBatch *completed, std::string *error);

private:
  bool Finalize(skeleton::telemetry::SkeletonBatch *completed, bool slide,
                std::string *error);

  BatchConfig config_;
  std::string session_id_;
  std::deque<Frame> frames_;
  uint64_t next_batch_seq_ = 1;
};

} // namespace bhoaneyes::telemetry
