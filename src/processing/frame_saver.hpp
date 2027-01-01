#pragma once

#include "capture/camera.h"
#include "telemetry/batch_builder.h"

namespace bhoaneyes::processing {
struct FrameSaverConfig {
  bool enabled = true;
  std::string output_dir = "captures";
  size_t max_saved = 20;
  size_t save_every = 30;
  bool only_detected = true;
  size_t max_pending = 120;
};
class FrameSaver {
public:
  explicit FrameSaver(FrameSaverConfig config = {});
  void StageFrame(const capture::Frame &frame);
  void CommitBatch(const skeleton::telemetry::SkeletonBatch &batch);

  size_t saved_count() { return saved_count_; }

private:
  bool WritePpm(const std::string &path, const capture::Frame &frame) const;
  void
  AppendKeypointLine(const std::string &batch_id,
                     const skeleton::telemetry::SkeletonFrame &frame) const;
  void PruneBefore(uint64_t min_frame_seq);

  FrameSaverConfig config_;
  std::unordered_map<uint64_t, capture::Frame> pending_;
  size_t eligible_seen_ = 0;
  size_t saved_count_ = 0;
};
} // namespace bhoaneyes::processing
