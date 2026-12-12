/**
 * @file hailo_pose.cpp
 * @brief Implementation of Hailo-8 YOLOv8-pose inference.
 */

#include "processing/hailo_pose.h"

#include "processing/letterbox.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#ifdef BHOANEYES_HAVE_HAILO

#include <hailo/hailort.hpp>

namespace hr = hailort;

#endif

namespace bhoaneyes::processing {

#ifdef BHOANEYES_HAVE_HAILO

namespace {

constexpr int kBoxesPerCell = 64; // 4 sides * 16 DFL bins
constexpr int kDflBins = 16;

std::string StatusText(const std::string &what, hailo_status status) {
  return what + " (hailo_status=" + std::to_string(static_cast<int>(status)) +
         ")";
}

struct Box {
  float x1 = 0.0f;
  float y1 = 0.0f;
  float x2 = 0.0f;
  float y2 = 0.0f;
};

struct Candidate {
  float score = 0.0f;
  Box box;
  std::vector<Keypoint> keypoints;
};

struct ScaleTensors {
  int height = 0;
  int width = 0;
  const float *boxes = nullptr;
  const float *scores = nullptr;
  const float *keypoints = nullptr;
};

float SoftmaxDistance(const float *logits) {
  float maximum = logits[0];
  for (int i = 1; i < kDflBins; ++i) {
    maximum = std::max(maximum, logits[i]);
  }
  float sum = 0.0f;
  for (int i = 0; i < kDflBins; ++i)
    sum += std::exp(logits[i] - maximum);
  float expected = 0.0f;
  for (int i = 0; i < kDflBins; ++i) {
    const float probability = std::exp(logits[i] - maximum) / sum;
    expected += probability * static_cast<float>(i);
  }
  return expected;
}

float Sigmoid(float value) { return 1.0f / (1.0f + std::exp(-value)); }

float IntersectionOverUnion(const Box &a, const Box &b) {
  const float overlap_w =
      std::max(0.0f, std::min(a.x2, b.x2) - std::max(a.x1, b.x1));
  const float overlap_h =
      std::max(0.0f, std::min(a.y2, b.y2) - std::max(a.y1, b.y1));
  const float overlap = overlap_w * overlap_h;
  if (overlap <= 0.0f)
    return 0.0f;
  const float area_a = (a.x2 - a.x1) * (a.y2 - a.y1);
  const float area_b = (b.x2 - b.x1) * (b.y2 - b.y1);
  const float total = area_a + area_b - overlap;
  return total > 0.0f ? overlap / total : 0.0f;
}

} // namespace

struct HailoPoseDetector::Impl {
  std::unique_ptr<hr::VDevice> device;
  std::shared_ptr<hr::ConfiguredNetworkGroup> network_group;
  std::unique_ptr<hr::InputVStream> input;
  std::vector<hr::OutputVStream> outputs;

  int input_width = 0;
  int input_height = 0;
  int input_channels = 0;
};

HailoPoseDetector::HailoPoseDetector() : impl_(std::make_unique<Impl>()) {}
HailoPoseDetector::~HailoPoseDetector() = default;

bool HailoPoseDetector::ready() const {
  return impl_ && impl_->input != nullptr && !impl_->outputs.empty();
}

int HailoPoseDetector::input_width() const { return impl_->input_width; }
int HailoPoseDetector::input_height() const { return impl_->input_height; }

bool HailoPoseDetector::Load(const HailoConfig &config, std::string *error) {
  if (config.num_keypoints <= 0) {
    if (error)
      *error = "num_keypoints must be positive";
    return false;
  }
  if (config.hef_path.empty()) {
    if (error)
      *error = "HEF path is required";
    return false;
  }

  config_ = config;

  auto device = hr::VDevice::create();
  if (!device) {
    if (error) {
      *error = StatusText("cannot create Hailo VDevice", device.status());
    }
    return false;
  }
  impl_->device = device.release();

  auto hef = hr::Hef::create(config_.hef_path);
  if (!hef) {
    if (error) {
      *error = StatusText("cannot open HEF " + config_.hef_path, hef.status());
    }
    return false;
  }

  auto network_groups = impl_->device->configure(hef.value());
  if (!network_groups) {
    if (error) {
      *error = StatusText("cannot configure HEF", network_groups.status());
    }
    return false;
  }
  if (network_groups.value().size() != 1) {
    if (error)
      *error = "HEF must contain exactly one network group";
    return false;
  }
  impl_->network_group = network_groups.value().front();

  auto input_infos = impl_->network_group->get_input_vstream_infos();
  if (!input_infos || input_infos.value().size() != 1) {
    if (error)
      *error = "HEF must expose exactly one input stream";
    return false;
  }
  const auto &input_info = input_infos.value().front();
  impl_->input_height = static_cast<int>(input_info.shape.height);
  impl_->input_width = static_cast<int>(input_info.shape.width);
  impl_->input_channels = static_cast<int>(input_info.shape.features);
  if (impl_->input_width <= 0 || impl_->input_height <= 0 ||
      impl_->input_channels != 3) {
    if (error) {
      *error = "HEF input must be RGB (height, width, 3); got " +
               std::to_string(impl_->input_height) + "x" +
               std::to_string(impl_->input_width) + "x" +
               std::to_string(impl_->input_channels);
    }
    return false;
  }

  // Raw YOLOv8-pose heads: 3 scales * (64 box, 1 score, 3*17 keypoints).
  auto output_infos = impl_->network_group->get_output_vstream_infos();
  if (!output_infos) {
    if (error) {
      *error = StatusText("cannot query HEF outputs", output_infos.status());
    }
    return false;
  }
  const int expected_keypoint_features = config_.num_keypoints * 3;
  int box_count = 0;
  int score_count = 0;
  int keypoint_count = 0;
  for (const auto &info : output_infos.value()) {
    const int features = static_cast<int>(info.shape.features);
    if (features == kBoxesPerCell) {
      ++box_count;
    } else if (features == 1) {
      ++score_count;
    } else if (features == expected_keypoint_features) {
      ++keypoint_count;
    }
  }
  if (box_count != 3 || score_count != 3 || keypoint_count != 3) {
    if (error) {
      *error =
          "HEF does not expose raw YOLOv8-pose heads: expected 3x box(64), "
          "3x score(1), 3x keypoints(" +
          std::to_string(expected_keypoint_features) + "), got " +
          std::to_string(box_count) + "/" + std::to_string(score_count) + "/" +
          std::to_string(keypoint_count);
    }
    return false;
  }

  auto input_params = impl_->network_group->make_input_vstream_params(
      false, HAILO_FORMAT_TYPE_UINT8, HAILO_DEFAULT_VSTREAM_TIMEOUT_MS,
      HAILO_DEFAULT_VSTREAM_QUEUE_SIZE);
  if (!input_params) {
    if (error) {
      *error = StatusText("cannot create input params", input_params.status());
    }
    return false;
  }
  for (auto &entry : input_params.value()) {
    entry.second.user_buffer_format.order = HAILO_FORMAT_ORDER_NHWC;
  }
  auto input_streams = hr::VStreamsBuilder::create_input_vstreams(
      *impl_->network_group, input_params.value());
  if (!input_streams || input_streams->size() != 1) {
    if (error)
      *error = "cannot create Hailo input stream";
    return false;
  }
  auto input_vector = input_streams.release();
  impl_->input =
      std::make_unique<hr::InputVStream>(std::move(input_vector.front()));

  auto output_params = impl_->network_group->make_output_vstream_params(
      false, HAILO_FORMAT_TYPE_FLOAT32, HAILO_DEFAULT_VSTREAM_TIMEOUT_MS,
      HAILO_DEFAULT_VSTREAM_QUEUE_SIZE);
  if (!output_params) {
    if (error) {
      *error =
          StatusText("cannot create output params", output_params.status());
    }
    return false;
  }
  for (auto &entry : output_params.value()) {
    entry.second.user_buffer_format.order = HAILO_FORMAT_ORDER_NHWC;
  }
  auto output_streams = hr::VStreamsBuilder::create_output_vstreams(
      *impl_->network_group, output_params.value());
  if (!output_streams) {
    if (error) {
      *error = StatusText("cannot create Hailo output streams",
                          output_streams.status());
    }
    return false;
  }
  impl_->outputs = output_streams.release();
  return true;
}

bool HailoPoseDetector::Infer(const capture::Frame &frame, PoseFrame *output,
                              std::string *error) {
  if (!ready() || output == nullptr) {
    if (error)
      *error = "Hailo detector is not loaded";
    return false;
  }
  if (error == nullptr)
    return false;
  error->clear();

  output->frame_seq = frame.frame_seq;
  output->capture_ts_ns = frame.capture_ts_ns;
  output->detected = false;
  output->bbox_confidence = 0.0f;
  output->keypoints.clear();

  const int input_w = impl_->input_width;
  const int input_h = impl_->input_height;

  cv::Mat canvas;
  LetterboxTransform transform;
  if (!BuildLetterboxInput(frame, input_w, input_h, &canvas, &transform,
                           error)) {
    return false;
  }

  const size_t input_bytes =
      static_cast<size_t>(input_w) * input_h * impl_->input_channels;
  if (canvas.total() * canvas.elemSize() != input_bytes) {
    *error = "Hailo input buffer size mismatch";
    return false;
  }

  hailo_status status =
      impl_->input->write(hr::MemoryView(canvas.data, input_bytes));
  if (status != HAILO_SUCCESS) {
    *error = StatusText("Hailo input write failed", status);
    return false;
  }

  struct RawTensor {
    int height = 0;
    int width = 0;
    int features = 0;
    std::vector<float> values;
  };

  std::vector<RawTensor> tensors;
  tensors.reserve(impl_->outputs.size());
  for (auto &stream : impl_->outputs) {
    const auto &info = stream.get_info();
    RawTensor tensor;
    tensor.height = static_cast<int>(info.shape.height);
    tensor.width = static_cast<int>(info.shape.width);
    tensor.features = static_cast<int>(info.shape.features);
    const size_t bytes = stream.get_frame_size();
    const size_t expected = static_cast<size_t>(tensor.height) * tensor.width *
                            tensor.features * sizeof(float);
    if (bytes != expected) {
      *error = "unexpected Hailo output size for " + std::string(info.name);
      return false;
    }
    tensor.values.resize(bytes / sizeof(float));
    status = stream.read(hr::MemoryView(tensor.values.data(), bytes));
    if (status != HAILO_SUCCESS) {
      *error = StatusText("Hailo output read failed", status);
      return false;
    }
    tensors.push_back(std::move(tensor));
  }

  std::map<int, ScaleTensors> scales;
  const int expected_keypoint_features = config_.num_keypoints * 3;
  for (const auto &tensor : tensors) {
    if (tensor.features != kBoxesPerCell && tensor.features != 1 &&
        tensor.features != expected_keypoint_features) {
      *error = "unexpected YOLO output with " +
               std::to_string(tensor.features) + " features";
      return false;
    }
    ScaleTensors &scale_tensors = scales[tensor.height];
    if (scale_tensors.height == 0) {
      scale_tensors.height = tensor.height;
      scale_tensors.width = tensor.width;
    } else if (scale_tensors.width != tensor.width) {
      *error = "YOLO scale tensors have mismatched width/height";
      return false;
    }

    if (tensor.features == kBoxesPerCell) {
      scale_tensors.boxes = tensor.values.data();
    } else if (tensor.features == 1) {
      scale_tensors.scores = tensor.values.data();
    } else {
      scale_tensors.keypoints = tensor.values.data();
    }
  }

  if (scales.size() != 3) {
    *error = "expected 3 YOLO scales, got " + std::to_string(scales.size());
    return false;
  }

  std::vector<Candidate> candidates;
  for (const auto &entry : scales) {
    const ScaleTensors &tensors_at_scale = entry.second;
    if (tensors_at_scale.boxes == nullptr ||
        tensors_at_scale.scores == nullptr ||
        tensors_at_scale.keypoints == nullptr) {
      *error = "incomplete YOLO scale tensors";
      return false;
    }
    if (tensors_at_scale.width <= 0 || tensors_at_scale.height <= 0 ||
        input_w % tensors_at_scale.width != 0 ||
        input_h % tensors_at_scale.height != 0) {
      *error = "invalid YOLO scale geometry";
      return false;
    }
    const int stride_x = input_w / tensors_at_scale.width;
    const int stride_y = input_h / tensors_at_scale.height;
    if (stride_x != stride_y) {
      *error = "non-square YOLO stride is unsupported";
      return false;
    }
    const float stride = static_cast<float>(stride_x);

    for (int y = 0; y < tensors_at_scale.height; ++y) {
      for (int x = 0; x < tensors_at_scale.width; ++x) {
        const int cell = y * tensors_at_scale.width + x;
        const float confidence = tensors_at_scale.scores[cell];
        if (!std::isfinite(confidence) ||
            confidence < config_.confidence_threshold) {
          continue;
        }

        const float *box_logits =
            tensors_at_scale.boxes + static_cast<size_t>(cell) * kBoxesPerCell;
        float distances[4];
        for (int side = 0; side < 4; ++side) {
          distances[side] =
              SoftmaxDistance(box_logits + side * kDflBins) * stride;
        }

        const float center_x = (static_cast<float>(x) + 0.5f) * stride;
        const float center_y = (static_cast<float>(y) + 0.5f) * stride;

        Candidate candidate;
        candidate.score = std::clamp(confidence, 0.0f, 1.0f);
        candidate.box.x1 = center_x - distances[0];
        candidate.box.y1 = center_y - distances[1];
        candidate.box.x2 = center_x + distances[2];
        candidate.box.y2 = center_y + distances[3];

        const float *kp = tensors_at_scale.keypoints +
                          static_cast<size_t>(cell) *
                              static_cast<size_t>(expected_keypoint_features);

        candidate.keypoints.reserve(static_cast<size_t>(config_.num_keypoints));
        for (int joint = 0; joint < config_.num_keypoints; ++joint) {
          const float raw_x = kp[joint * 3 + 0];
          const float raw_y = kp[joint * 3 + 1];
          const float raw_score = kp[joint * 3 + 2];

          Keypoint keypoint;
          keypoint.joint_id = static_cast<uint32_t>(joint);
          const float px = stride * (2.0f * raw_x - 0.5f) + center_x;
          const float py = stride * (2.0f * raw_y - 0.5f) + center_y;
          if (std::isfinite(px) && std::isfinite(py)) {
            keypoint.x =
                std::clamp(px / static_cast<float>(input_w), 0.0f, 1.0f);
            keypoint.y =
                std::clamp(py / static_cast<float>(input_h), 0.0f, 1.0f);
          }
          keypoint.confidence = std::isfinite(raw_score)
                                    ? std::clamp(Sigmoid(raw_score), 0.0f, 1.0f)
                                    : 0.0f;
          candidate.keypoints.push_back(keypoint);
        }
        candidates.push_back(std::move(candidate));
      }
    }
  }

  std::sort(
      candidates.begin(), candidates.end(),
      [](const Candidate &a, const Candidate &b) { return a.score > b.score; });

  std::vector<Candidate> kept;
  kept.reserve(candidates.size());
  for (auto &candidate : candidates) {
    bool suppressed = false;
    for (const auto &accepted : kept) {
      if (IntersectionOverUnion(candidate.box, accepted.box) >=
          config_.nms_threshold) {
        suppressed = true;
        break;
      }
    }
    if (!suppressed)
      kept.push_back(std::move(candidate));
  }

  if (kept.empty())
    return true;

  Candidate &best = kept.front();
  output->detected = true;
  output->bbox_confidence = best.score;
  output->keypoints = std::move(best.keypoints);
  MapKeypointsToTarget(transform, &output->keypoints);
  return true;
}

#else // !BHOANEYES_HAVE_HAILO

struct HailoPoseDetector::Impl {};

HailoPoseDetector::HailoPoseDetector() : impl_(std::make_unique<Impl>()) {}
HailoPoseDetector::~HailoPoseDetector() = default;

bool HailoPoseDetector::ready() const { return false; }

int HailoPoseDetector::input_width() const { return 0; }
int HailoPoseDetector::input_height() const { return 0; }

bool HailoPoseDetector::Load(const HailoConfig &config, std::string *error) {
  config_ = config;
  if (error) {
    *error =
        "this build has no HailoRT support; install HailoRT and rebuild to use "
        "camera mode";
  }
  return false;
}

bool HailoPoseDetector::Infer(const capture::Frame &, PoseFrame *,
                              std::string *error) {
  if (error)
    *error = "this build has no HailoRT support";
  return false;
}

#endif // BHOANEYES_HAVE_HAILO

} // namespace bhoaneyes::processing
