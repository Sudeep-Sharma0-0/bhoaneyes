/**
 * @file batch_builder.cpp
 * @brief Implementation of keypoint batch windowing.
 */

#include "telemetry/batch_builder.h"

#include "common/uuid.h"

#include <utility>

namespace bhoaneyes::telemetry {

BatchBuilder::BatchBuilder(BatchConfig config) : config_(std::move(config)) {}

void BatchBuilder::SetSessionId(std::string session_id) {
  session_id_ = std::move(session_id);
}

bool BatchBuilder::AddFrame(const Frame &frame,
                            skeleton::telemetry::SkeletonBatch *completed,
                            std::string *error) {
  if (completed == nullptr || error == nullptr)
    return false;
  completed->Clear();
  error->clear();

  if (!frame.keypoints.empty() && frame.bbox_confidence <= 0.0f) {
    *error = "frame has keypoints but no bbox confidence";
    return false;
  }
  if (frame.keypoints.empty() && frame.bbox_confidence != 0.0f) {
    *error = "frame has no keypoints but a non-zero bbox confidence";
    return false;
  }

  frames_.push_back(frame);

  const bool full = frames_.size() >= config_.max_frames;
  const bool expired = frame.capture_ts_ns - frames_.front().capture_ts_ns >=
                       config_.max_window_ns;
  if (!full && !expired)
    return false;

  return Finalize(completed, /*slide=*/true, error);
}

bool BatchBuilder::Flush(skeleton::telemetry::SkeletonBatch *completed,
                         std::string *error) {
  if (completed == nullptr || error == nullptr)
    return false;
  completed->Clear();
  error->clear();
  if (frames_.empty())
    return false;
  return Finalize(completed, false, error);
}

bool BatchBuilder::Finalize(skeleton::telemetry::SkeletonBatch *completed,
                            bool slide, std::string *error) {
  if (frames_.empty()) {
    *error = "cannot finalize an empty batch";
    return false;
  }
  if (session_id_.empty()) {
    *error = "cannot finalize a batch without a session";
    return false;
  }

  completed->set_batch_id(bhoaneyes::common::GenerateUuidV7());
  completed->set_device_id(config_.device_id);
  completed->set_session_id(session_id_);
  completed->set_batch_seq(next_batch_seq_++);
  completed->set_window_start_ts_ns(frames_.front().capture_ts_ns);
  completed->set_window_end_ts_ns(frames_.back().capture_ts_ns);

  auto *transform = completed->mutable_coord_transform();
  transform->set_norm_width(config_.norm_width);
  transform->set_norm_height(config_.norm_height);
  transform->set_target_width(config_.target_width);
  transform->set_target_height(config_.target_height);
  transform->set_letterboxed(config_.letterboxed);

  for (const auto &frame : frames_) {
    auto *out = completed->add_frames();
    out->set_frame_seq(frame.frame_seq);
    out->set_capture_ts_ns(frame.capture_ts_ns);
    out->set_bbox_confidence(frame.bbox_confidence);
    for (const auto &source : frame.keypoints) {
      auto *keypoint = out->add_keypoints();
      keypoint->set_joint_id(source.joint_id);
      keypoint->set_x(source.x);
      keypoint->set_y(source.y);
      keypoint->set_confidence(source.confidence);
    }
  }

  if (slide && config_.stride_frames > 0 &&
      config_.stride_frames < config_.max_frames) {
    const size_t pop_count = std::min(config_.stride_frames, frames_.size());
    for (size_t i = 0; i < pop_count; i++) {
      frames_.pop_front();
    }
  } else {
    frames_.clear();
  }
  return true;
}

} // namespace bhoaneyes::telemetry
