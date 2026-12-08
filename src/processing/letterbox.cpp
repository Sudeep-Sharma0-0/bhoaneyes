/**
 * @file letterbox.cpp
 * @brief Implementation of letterbox preprocessing and coordinate mapping.
 */

#include "processing/letterbox.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bhoaneyes::processing {

LetterboxTransform ComputeLetterbox(int frame_width, int frame_height,
                                    int input_width, int input_height) {
  LetterboxTransform transform;
  if (frame_width <= 0 || frame_height <= 0 || input_width <= 0 ||
      input_height <= 0) {
    return transform;
  }

  transform.input_width = input_width;
  transform.input_height = input_height;

  const double scale_x = static_cast<double>(input_width) / frame_width;
  double scale = scale_x;
  transform.content_width = input_width;
  transform.content_height =
      std::max(1, static_cast<int>(std::lround(frame_height * scale)));

  // Portrait or unusually tall sources cannot be filled width-first, so fall
  // back to height-first scaling.
  if (transform.content_height > input_height) {
    scale = static_cast<double>(input_height) / frame_height;
    transform.content_height = input_height;
    transform.content_width =
        std::max(1, static_cast<int>(std::lround(frame_width * scale)));
  }

  transform.pad_x = (input_width - transform.content_width) / 2;
  transform.pad_y = (input_height - transform.content_height) / 2;
  return transform;
}

bool BuildLetterboxInput(const capture::Frame& frame, int input_width,
                         int input_height, cv::Mat* canvas,
                         LetterboxTransform* transform, std::string* error) {
  if (canvas == nullptr || transform == nullptr || error == nullptr) {
    return false;
  }
  if (frame.width <= 0 || frame.height <= 0 || frame.stride <= 0 ||
      frame.rgb.size() < static_cast<size_t>(frame.stride) * frame.height) {
    *error = "capture frame is invalid";
    return false;
  }

  *transform = ComputeLetterbox(frame.width, frame.height, input_width,
                                input_height);
  if (transform->content_width <= 0 || transform->content_height <= 0) {
    *error = "cannot compute letterbox geometry";
    return false;
  }

  const cv::Mat source(frame.height, frame.width, CV_8UC3,
                       const_cast<uint8_t*>(frame.rgb.data()), frame.stride);
  cv::Mat resized;
  cv::resize(source, resized,
             cv::Size(transform->content_width, transform->content_height));

  const int pad_right =
      input_width - transform->content_width - transform->pad_x;
  const int pad_bottom =
      input_height - transform->content_height - transform->pad_y;

  if (transform->pad_x == 0 && transform->pad_y == 0 && pad_right == 0 &&
      pad_bottom == 0) {
    *canvas = resized.isContinuous() ? resized : resized.clone();
    return true;
  }

  cv::copyMakeBorder(resized, *canvas, transform->pad_y, pad_bottom,
                     transform->pad_x, pad_right, cv::BORDER_CONSTANT,
                     cv::Scalar(114, 114, 114));
  if (!canvas->isContinuous()) *canvas = canvas->clone();
  return true;
}

void MapKeypointsToTarget(const LetterboxTransform& transform,
                          std::vector<Keypoint>* keypoints) {
  if (keypoints == nullptr || transform.input_width <= 0 ||
      transform.input_height <= 0 || transform.content_width <= 0 ||
      transform.content_height <= 0) {
    return;
  }

  const float pad_x_frac =
      static_cast<float>(transform.pad_x) / transform.input_width;
  const float pad_y_frac =
      static_cast<float>(transform.pad_y) / transform.input_height;
  const float content_w_frac =
      static_cast<float>(transform.content_width) / transform.input_width;
  const float content_h_frac =
      static_cast<float>(transform.content_height) / transform.input_height;

  for (auto& keypoint : *keypoints) {
    const float x = (keypoint.x - pad_x_frac) / content_w_frac;
    const float y = (keypoint.y - pad_y_frac) / content_h_frac;
    keypoint.x = std::clamp(x, 0.0f, 1.0f);
    keypoint.y = std::clamp(y, 0.0f, 1.0f);
  }
}

} // namespace bhoaneyes::processing
