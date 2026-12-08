/**
 * @file camera.h
 * @brief GStreamer-backed RGB camera capture.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bhoaneyes::capture {

/** @brief Camera device and GStreamer pipeline settings. */
struct CameraConfig {
  std::string device = "/dev/video0";
  int width = 1280;
  int height = 720;
  int fps = 30;

  /// Whether the source delivers MJPEG that must be decoded.
  bool decode_jpeg = true;

  /// Optional v4l2 source caps; overrides the default caps when non-empty.
  std::string source_caps;

  /// Optional full pipeline. It must end with an appsink named "outsink"
  /// producing video/x-raw,format=RGB.
  std::string pipeline_override;
};

/** @brief One captured RGB frame. */
struct Frame {
  std::vector<uint8_t> rgb; ///< Packed RGB rows, `stride` bytes per row.
  int width = 0;
  int height = 0;
  int stride = 0;
  uint64_t frame_seq = 0;
  int64_t capture_ts_ns = 0;
};

/** @brief Outcome of a frame pull. */
enum class PullResult {
  kFrame,
  kTimeout,
  kEndOfStream,
  kError,
};

/**
 * @brief Pulls RGB frames from a V4L2 camera through GStreamer.
 *
 * The default pipeline requests the configured resolution and framerate from
 * the device, decodes MJPEG when enabled, converts to RGB, and drops stale
 * buffers so the consumer always sees the newest frame.
 *
 * This class is not thread-safe.
 */
class Camera {
public:
  Camera();
  ~Camera();

  Camera(const Camera &) = delete;
  Camera &operator=(const Camera &) = delete;

  /**
   * @brief Builds the pipeline and puts it in PLAYING state.
   * @param config Capture settings.
   * @param error Receives a message on failure.
   * @return `true` on success.
   */
  bool Start(const CameraConfig &config, std::string *error);

  /**
   * @brief Pulls the next frame.
   * @param frame Receives the frame on `kFrame`.
   * @param timeout_ms Maximum wait, or a negative value to block forever.
   * @param error Receives a message on `kError`.
   * @return Frame, timeout, end-of-stream, or error status.
   */
  PullResult Pull(Frame *frame, int timeout_ms, std::string *error);

  /** @brief Moves the pipeline to NULL and releases its resources. */
  void Stop();

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace bhoaneyes::capture
