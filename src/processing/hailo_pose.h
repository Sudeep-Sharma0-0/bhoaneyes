/**
 * @file hailo_pose.h
 * @brief Hailo-8 YOLOv8-pose inference.
 */

#pragma once

#include "capture/camera.h"
#include "processing/pose.h"

#include <memory>
#include <string>

namespace bhoaneyes::processing {

/** @brief HEF path, decoder thresholds, and model metadata. */
struct HailoConfig {
  /// Compiled raw YOLOv8-pose HEF (Hailo Model Zoo style, 9 output tensors).
  std::string hef_path = "models/yolov8.hef";

  int num_keypoints = 17;
  float confidence_threshold = 0.25f;
  float nms_threshold = 0.45f;
};

/**
 * @brief Runs YOLOv8-pose on a Hailo-8 device and returns one person.
 *
 * The HEF must expose the raw pose heads: three scales, each with 64 box
 * features (16-bin DFL), one score feature, and `3 * num_keypoints` keypoint
 * features. Decoding, host-side NMS, letterbox removal, and target
 * normalisation all happen inside `Infer()`.
 *
 * When built without HailoRT, `Load()` fails with a clear message and the
 * transport can still be exercised through the keypoint replay mode.
 *
 * This class is not thread-safe.
 */
class HailoPoseDetector {
public:
  HailoPoseDetector();
  ~HailoPoseDetector();

  HailoPoseDetector(const HailoPoseDetector &) = delete;
  HailoPoseDetector &operator=(const HailoPoseDetector &) = delete;

  /**
   * @brief Opens the HEF and creates the Hailo input/output streams.
   * @param config HEF path and decoder settings.
   * @param error Receives a message on failure.
   * @return `true` on success.
   */
  bool Load(const HailoConfig &config, std::string *error);

  /**
   * @brief Runs inference and decodes the best person.
   * @param frame Captured RGB frame.
   * @param output Receives target-normalised keypoints, or `detected == false`
   *        when no candidate passes the threshold.
   * @param error Receives a message on failure.
   * @return `true` when inference itself succeeded.
   */
  bool Infer(const capture::Frame &frame, PoseFrame *output,
             std::string *error);

  /** @brief Active detector configuration. */
  const HailoConfig &config() const { return config_; }

  /** @brief Model input width in pixels, or zero before `Load()`. */
  int input_width() const;

  /** @brief Model input height in pixels, or zero before `Load()`. */
  int input_height() const;

  /** @brief Whether the detector is loaded and ready for inference. */
  bool ready() const;

private:
  struct Impl;
  HailoConfig config_;
  std::unique_ptr<Impl> impl_;
};

} // namespace bhoaneyes::processing
