/**
 * @file letterbox.h
 * @brief Letterbox preprocessing and target-normalisation mapping.
 */

#pragma once

#include "capture/camera.h"
#include "processing/pose.h"

#include <opencv2/core.hpp>

#include <string>
#include <vector>

namespace bhoaneyes::processing {

/**
 * @brief Geometry of one camera-to-model letterbox.
 *
 * All paddings and content sizes are in model-input pixels.
 */
struct LetterboxTransform {
  int input_width = 0;
  int input_height = 0;
  int content_width = 0;
  int content_height = 0;
  int pad_x = 0;
  int pad_y = 0;
};

/**
 * @brief Computes a centred letterbox for a camera frame.
 *
 * The frame is scaled so its width fills the model input; the height is
 * padded symmetrically. Portrait sources fall back to height-first scaling so
 * the content still fits the canvas.
 *
 * @param frame_width Camera frame width in pixels.
 * @param frame_height Camera frame height in pixels.
 * @param input_width Model input width in pixels.
 * @param input_height Model input height in pixels.
 * @return Transform; `content_width` and `content_height` are zero on invalid
 *         input.
 */
LetterboxTransform ComputeLetterbox(int frame_width, int frame_height,
                                    int input_width, int input_height);

/**
 * @brief Resizes and pads one captured frame into an RGB model canvas.
 * @param frame Captured RGB frame.
 * @param input_width Model input width.
 * @param input_height Model input height.
 * @param canvas Receives a continuous RGB `CV_8UC3` canvas.
 * @param transform Receives the applied geometry.
 * @param error Receives a message on failure.
 * @return `true` on success.
 */
bool BuildLetterboxInput(const capture::Frame& frame, int input_width,
                         int input_height, cv::Mat* canvas,
                         LetterboxTransform* transform, std::string* error);

/**
 * @brief Removes letterbox padding and normalises to the target canvas.
 *
 * Input coordinates are relative to the model canvas. After this call they
 * are `[0,1]` fractions of the target canvas, so the backend only multiplies
 * by `target_width` and `target_height`.
 *
 * @param transform Geometry used to build the model input.
 * @param keypoints Keypoints to rewrite in place.
 */
void MapKeypointsToTarget(const LetterboxTransform& transform,
                          std::vector<Keypoint>* keypoints);

} // namespace bhoaneyes::processing
