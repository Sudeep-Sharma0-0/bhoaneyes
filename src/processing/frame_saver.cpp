/**
 * @file frame_saver.cpp
 * @brief Implementation of batch-indexed RGB frame saving.
 */

#include "processing/frame_saver.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace bhoaneyes::processing {

FrameSaver::FrameSaver(FrameSaverConfig config) : config_(std::move(config)) {
  if (config_.save_every == 0)
    config_.save_every = 1;
}

void FrameSaver::StageFrame(const capture::Frame &frame) {
  if (!config_.enabled)
    return;
  if (config_.max_saved > 0 && saved_count_ >= config_.max_saved) {
    pending_.clear();
    return;
  }

  pending_[frame.frame_seq] = frame;

  while (pending_.size() > config_.max_pending) {
    auto oldest = std::min_element(
        pending_.begin(), pending_.end(),
        [](const auto &a, const auto &b) { return a.first < b.first; });
    pending_.erase(oldest);
  }
}

void FrameSaver::CommitBatch(const skeleton::telemetry::SkeletonBatch &batch) {
  if (!config_.enabled || batch.frames_size() == 0)
    return;

  if (config_.max_saved == 0 || saved_count_ < config_.max_saved) {
    std::error_code ec;
    std::filesystem::create_directories(config_.output_dir, ec);
    if (!ec) {
      for (const auto &sf : batch.frames()) {
        if (config_.max_saved > 0 && saved_count_ >= config_.max_saved)
          break;
        if (config_.only_detected && sf.keypoints_size() == 0)
          continue;

        const bool pick = (eligible_seen_ % config_.save_every == 0);
        ++eligible_seen_;
        if (!pick)
          continue;

        auto it = pending_.find(sf.frame_seq());
        if (it == pending_.end())
          continue;

        const std::string path = config_.output_dir + "/" + batch.batch_id() +
                                 "_" + std::to_string(sf.frame_seq()) + ".ppm";
        if (WritePpm(path, it->second)) {
          AppendKeypointLine(batch.batch_id(), sf);
          ++saved_count_;
          std::cout << "[bhoaneyes] saved " << path << "\n";
        }
      }
    }
  }

  PruneBefore(batch.frames(0).frame_seq());
}

bool FrameSaver::WritePpm(const std::string &path,
                          const capture::Frame &frame) const {
  std::ofstream img(path, std::ios::binary);
  if (!img)
    return false;
  img << "P6\n" << frame.width << " " << frame.height << "\n255\n";
  const auto row_bytes = static_cast<std::streamsize>(frame.width) * 3;
  for (int y = 0; y < frame.height; ++y) {
    img.write(reinterpret_cast<const char *>(
                  frame.rgb.data() + static_cast<size_t>(y) * frame.stride),
              row_bytes);
  }
  return static_cast<bool>(img);
}

void FrameSaver::AppendKeypointLine(
    const std::string &batch_id,
    const skeleton::telemetry::SkeletonFrame &frame) const {
  std::ofstream kp(config_.output_dir + "/keypoints.txt", std::ios::app);
  if (!kp)
    return;
  kp << batch_id << " " << frame.frame_seq() << " " << frame.capture_ts_ns()
     << " " << frame.bbox_confidence();
  for (const auto &k : frame.keypoints()) {
    kp << " " << k.joint_id() << ":" << k.x() << ":" << k.y() << ":"
       << k.confidence();
  }
  kp << "\n";
}

void FrameSaver::PruneBefore(uint64_t min_frame_seq) {
  for (auto it = pending_.begin(); it != pending_.end();) {
    if (it->first < min_frame_seq) {
      it = pending_.erase(it);
    } else {
      ++it;
    }
  }
}

} // namespace bhoaneyes::processing
