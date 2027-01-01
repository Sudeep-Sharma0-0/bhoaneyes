/**
 * @file main.cpp
 * @brief Edge executable: capture, infer, and stream keypoint batches.
 */

#include "capture/camera.h"
#include "common/ed25519.h"
#include "edge/keypoint_source.h"
#include "processing/frame_saver.hpp"
#include "processing/hailo_pose.h"
#include "telemetry/batch_builder.h"
#include "telemetry/batch_queue.h"
#include "telemetry/telemetry_client.h"

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> g_stop{false};

void HandleSignal(int) { g_stop.store(true); }

void InstallSignals() {
  struct sigaction action {};
  action.sa_handler = HandleSignal;
  sigemptyset(&action.sa_mask);
  sigaction(SIGINT, &action, nullptr);
  sigaction(SIGTERM, &action, nullptr);
  std::signal(SIGPIPE, SIG_IGN);
}

struct Options {
  std::string server = "127.0.0.1:50051";
  std::string device_id;
  std::string private_key_path;
  std::string keypoints_path; ///< Empty selects live camera mode.
  std::string model_path = "models/yolov8.hef";
  size_t batch_frames = 30;
  size_t batch_stride = 0;
  size_t queue_capacity = 6;
  int64_t batch_window_ms = 1000;
  uint32_t target_width = 1920;
  uint32_t target_height = 1080;

  std::string camera_device = "/dev/video0";
  int camera_width = 1280;
  int camera_height = 720;
  int camera_fps = 60;
  bool camera_jpeg = true;
  std::string camera_caps;
  std::string camera_pipeline;

  float confidence = 0.25f;
  float nms = 0.45f;
  int keypoints = 17;
  uint64_t max_batches = 0; ///< Zero runs until interrupted.
};

void PrintUsage() {
  std::cout
      << "Usage: bhoaneyes_edge --device-id UUID --private-key FILE [options]\n"
      << "\n"
      << "Sources:\n"
      << "  --keypoints FILE       replay keypoints instead of the camera; "
         "- for stdin\n"
      << "  --camera DEVICE        V4L2 device (default /dev/video0)\n"
      << "  --width N              capture width (default 1280)\n"
      << "  --height N             capture height (default 720)\n"
      << "  --fps N                capture framerate (default 60)\n"
      << "  --jpeg 0|1             source is MJPEG (default 1)\n"
      << "  --caps CAPS            override v4l2 source caps\n"
      << "  --pipeline PIPELINE    full GStreamer pipeline override\n"
      << "\n"
      << "Hailo:\n"
      << "  --model FILE           raw YOLOv8-pose HEF "
         "(default models/yolov8.hef)\n"
      << "  --confidence F         detection threshold (default 0.25)\n"
      << "  --nms F                NMS threshold (default 0.45)\n"
      << "  --keypoint-count N     joints per person (default 17)\n"
      << "\n"
      << "Transport:\n"
      << "  --server ADDR          backend address (default 127.0.0.1:50051)\n"
      << "  --model-tag TAG        model identifier "
         "(default: detector tag for camera, yolov8-pose for replay)\n"
      << "  --batch-frames N       frames per batch (default 30)\n"
      << "  --batch-window-ms N    max window duration (default 1000)\n"
      << "  --target-width N       target canvas width (default 1920)\n"
      << "  --target-height N      target canvas height (default 1080)\n"
      << "  --max-batches N        stop after N batches, 0 = forever (default "
         "0)\n";
}

bool ParseI64(const std::string &text, int64_t *value) {
  char *end = nullptr;
  errno = 0;
  const long long parsed = std::strtoll(text.c_str(), &end, 10);
  if (end == text.c_str() || *end != '\0' || errno == ERANGE)
    return false;
  *value = parsed;
  return true;
}

bool ParseFloat(const std::string &text, float *value) {
  char *end = nullptr;
  const float parsed = std::strtof(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0')
    return false;
  *value = parsed;
  return true;
}

bool ParseBool(const std::string &text, bool *value) {
  if (text.empty() || text == "1" || text == "true" || text == "yes" ||
      text == "on") {
    *value = true;
    return true;
  }
  if (text == "0" || text == "false" || text == "no" || text == "off") {
    *value = false;
    return true;
  }
  return false;
}

bool ParseOptions(int argc, char **argv, Options *options, std::string *error) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto value = [&](std::string *out) {
      if (i + 1 >= argc) {
        *error = "missing value for " + arg;
        return false;
      }
      *out = argv[++i];
      return true;
    };

    if (arg == "--help" || arg == "-h") {
      PrintUsage();
      std::exit(0);
    } else if (arg == "--server") {
      if (!value(&options->server))
        return false;
    } else if (arg == "--device-id") {
      if (!value(&options->device_id))
        return false;
    } else if (arg == "--private-key") {
      if (!value(&options->private_key_path))
        return false;
    } else if (arg == "--keypoints") {
      if (!value(&options->keypoints_path))
        return false;
    } else if (arg == "--model") {
      if (!value(&options->model_path))
        return false;
    } else if (arg == "--camera") {
      if (!value(&options->camera_device))
        return false;
    } else if (arg == "--caps") {
      if (!value(&options->camera_caps))
        return false;
    } else if (arg == "--pipeline") {
      if (!value(&options->camera_pipeline))
        return false;
    } else if (arg == "--width" || arg == "--height" || arg == "--fps" ||
               arg == "--keypoint-count" || arg == "--batch-frames" ||
               arg == "--batch-window-ms" || arg == "--target-width" ||
               arg == "--target-height" || arg == "--max-batches") {
      std::string text;
      if (!value(&text))
        return false;
      int64_t parsed = 0;
      if (!ParseI64(text, &parsed) || parsed < 0) {
        *error = arg + " must be a non-negative integer";
        return false;
      }
      if (arg == "--width") {
        options->camera_width = static_cast<int>(parsed);
      } else if (arg == "--height") {
        options->camera_height = static_cast<int>(parsed);
      } else if (arg == "--fps") {
        options->camera_fps = static_cast<int>(parsed);
      } else if (arg == "--keypoint-count") {
        options->keypoints = static_cast<int>(parsed);
      } else if (arg == "--batch-frames") {
        options->batch_frames = static_cast<size_t>(parsed);
      } else if (arg == "--batch-window-ms") {
        options->batch_window_ms = parsed;
      } else if (arg == "--target-width") {
        options->target_width = static_cast<uint32_t>(parsed);
      } else if (arg == "--target-height") {
        options->target_height = static_cast<uint32_t>(parsed);
      } else if (arg == "--batch-stride") {
        options->batch_stride = static_cast<size_t>(parsed);
      } else if (arg == "--queue-capacity") {
        options->queue_capacity = static_cast<size_t>(parsed);
      } else {
        options->max_batches = static_cast<uint64_t>(parsed);
      }
    } else if (arg == "--confidence") {
      std::string text;
      if (!value(&text))
        return false;
      if (!ParseFloat(text, &options->confidence)) {
        *error = "confidence must be a number";
        return false;
      }
    } else if (arg == "--nms") {
      std::string text;
      if (!value(&text))
        return false;
      if (!ParseFloat(text, &options->nms)) {
        *error = "nms must be a number";
        return false;
      }
    } else if (arg == "--jpeg") {
      std::string text;
      if (!value(&text))
        return false;
      if (!ParseBool(text, &options->camera_jpeg)) {
        *error = "jpeg must be a boolean";
        return false;
      }
    } else {
      *error = "unknown option: " + arg;
      return false;
    }
  }

  if (options->device_id.empty() || options->private_key_path.empty()) {
    *error = "device-id and private-key are required";
    return false;
  }
  if (options->batch_frames == 0 || options->batch_window_ms <= 0) {
    *error = "batch-frames and batch-window-ms must be positive";
    return false;
  }
  if (options->target_width == 0 || options->target_height == 0) {
    *error = "target dimensions must be positive";
    return false;
  }
  if (options->camera_width <= 0 || options->camera_height <= 0 ||
      options->camera_fps <= 0) {
    *error = "camera width, height and fps must be positive";
    return false;
  }
  if (options->keypoints <= 0) {
    *error = "keypoint-count must be positive";
    return false;
  }
  return true;
}

bool ReadPrivateKey(const std::string &path, bhoaneyes::common::Key *key,
                    std::string *error) {
  std::ifstream file(path);
  if (!file) {
    *error = "cannot open private key: " + path;
    return false;
  }
  std::string hex;
  file >> hex;
  if (!bhoaneyes::common::ParsePrivateKeyHex(hex, key)) {
    *error = "private key must be 64 hex characters (32 raw bytes)";
    return false;
  }
  return true;
}

bhoaneyes::telemetry::BatchConfig MakeBatchConfig(const Options &options,
                                                  uint32_t norm_width,
                                                  uint32_t norm_height) {
  bhoaneyes::telemetry::BatchConfig config;
  config.device_id = options.device_id;
  config.norm_width = norm_width;
  config.norm_height = norm_height;
  config.target_width = options.target_width;
  config.target_height = options.target_height;
  config.letterboxed = true;
  config.max_frames = options.batch_frames;
  config.max_window_ns = options.batch_window_ms * 1'000'000;
  config.stride_frames = options.batch_stride;
  return config;
}

struct SendStats {
  std::atomic<size_t> sent{0};
  std::atomic<size_t> persisted{0};
  std::atomic<size_t> rejected{0};
  std::atomic<size_t> dropped{0};
};

void SendBatch(bhoaneyes::telemetry::TelemetryClient *client,
               const skeleton::telemetry::SkeletonBatch &batch,
               SendStats *stats, std::string *error) {
  skeleton::telemetry::SkeletonBatch signed_batch = batch;
  bhoaneyes::telemetry::AckResult result;
  if (!client->Send(&signed_batch, &result, error)) {
    std::cerr << "[bhoaneyes] batch " << batch.batch_id()
              << " failed: " << *error << "\n";
    ++stats->rejected;
    return;
  }
  ++stats->sent;
  if (result.success) {
    ++stats->persisted;
    std::cout << "[bhoaneyes] batch seq=" << batch.batch_seq()
              << " id=" << batch.batch_id() << " frames=" << batch.frames_size()
              << " success=true\n";
  } else {
    ++stats->rejected;
    std::cout << "[bhoaneyes] batch seq=" << batch.batch_seq()
              << " id=" << batch.batch_id()
              << " success=false batch process error=" << result.error << "\n";
  }
}

bool FlushBuilder(bhoaneyes::telemetry::BatchBuilder *builder,
                  bhoaneyes::telemetry::TelemetryClient *client,
                  SendStats *stats, std::string *error) {
  skeleton::telemetry::SkeletonBatch tail;
  if (!builder->Flush(&tail, error))
    return error->empty();
  SendBatch(client, tail, stats, error);
  return true;
}

int RunReplay(const Options &options,
              bhoaneyes::telemetry::TelemetryClient *client,
              bhoaneyes::telemetry::BatchBuilder *builder, SendStats *stats,
              std::string *error) {
  std::vector<bhoaneyes::telemetry::Frame> frames;
  if (!bhoaneyes::edge::LoadKeypointFrames(options.keypoints_path, &frames,
                                           error)) {
    return 1;
  }

  for (const auto &frame : frames) {
    skeleton::telemetry::SkeletonBatch completed;
    if (!builder->AddFrame(frame, &completed, error)) {
      if (!error->empty()) {
        std::cerr << "replay add frame error: " << *error << "\n";
        return 1;
      }
      continue;
    }
    SendBatch(client, completed, stats, error);
  }

  if (!FlushBuilder(builder, client, stats, error)) {
    std::cerr << "flush builder error: " << *error << "\n";
    return 1;
  }
  return 0;
}

int RunCamera(const Options &options,
              bhoaneyes::telemetry::TelemetryClient *client, SendStats *stats,
              std::string *error) {
  using namespace bhoaneyes;

  processing::HailoConfig pose_config;
  pose_config.hef_path = options.model_path;
  pose_config.num_keypoints = options.keypoints;
  pose_config.confidence_threshold = options.confidence;
  pose_config.nms_threshold = options.nms;

  processing::HailoPoseDetector detector;
  if (!detector.Load(pose_config, error)) {
    std::cerr << "pose detector error: " << *error << "\n";
    return 1;
  }
  std::cout << "[bhoaneyes] loaded Hailo model " << options.model_path
            << " input=" << detector.input_width() << "x"
            << detector.input_height() << "\n";

  telemetry::BatchConfig batch_config =
      MakeBatchConfig(options, static_cast<uint32_t>(detector.input_width()),
                      static_cast<uint32_t>(detector.input_height()));
  telemetry::BatchBuilder builder(batch_config);
  builder.SetSessionId(client->session_id());

  capture::CameraConfig camera_config;
  camera_config.device = options.camera_device;
  camera_config.width = options.camera_width;
  camera_config.height = options.camera_height;
  camera_config.fps = options.camera_fps;
  camera_config.decode_jpeg = options.camera_jpeg;
  camera_config.source_caps = options.camera_caps;
  camera_config.pipeline_override = options.camera_pipeline;

  capture::Camera camera;
  if (!camera.Start(camera_config, error)) {
    std::cerr << "camera error: " << *error << "\n";
    return 1;
  }
  std::cout << "[bhoaneyes] camera started " << options.camera_width << "x"
            << options.camera_height << " @" << options.camera_fps << "fps\n";

  size_t frames_seen = 0;
  size_t frames_detected = 0;
  bool camera_eos = false;

  if (!client->OpenStream(
          [stats](const telemetry::AckResult &ack) {
            if (ack.success) {
              ++stats->persisted;
              std::cout << "[bhoaneyes] ack id=" << ack.ack.batch_id()
                        << " success=true\n";
            } else {
              ++stats->rejected;
              std::cout << "[bhoaneyes] ack id=" << ack.ack.batch_id()
                        << " success=false stream error=" << ack.error << "\n";
            }
          },
          error)) {
    std::cerr << "open stream process error: " << *error << "\n";
    return 1;
  }

  telemetry::BatchQueue<skeleton::telemetry::SkeletonBatch> queue(
      options.queue_capacity);

  std::thread sender([&]() {
    skeleton::telemetry::SkeletonBatch batch;
    std::string send_error;
    while (queue.Pop(&batch)) {
      if (!client->WriteBatch(&batch, &send_error)) {
        std::cerr << "[bhoaneyes] batch " << batch.batch_id()
                  << " failed: " << send_error << "\n";
        ++stats->rejected;
        g_stop.store(true);
        break;
      }
      ++stats->sent;
      std::cout << "[bhoaneyes] queued->sent seq=" << batch.batch_seq()
                << " id=" << batch.batch_id()
                << " frames=" << batch.frames_size() << "\n";
    }
  });

  size_t queued_batches = 0;
  processing::FrameSaver saver;

  while (!g_stop.load()) {
    if (options.max_batches > 0 && queued_batches >= options.max_batches)
      break;

    capture::Frame frame;
    const capture::PullResult pull = camera.Pull(&frame, 200, error);
    if (pull == capture::PullResult::kTimeout)
      continue;
    if (pull == capture::PullResult::kEndOfStream) {
      camera_eos = true;
      break;
    }
    if (pull == capture::PullResult::kError) {
      std::cerr << "pull capture error: " << *error << "\n";
      break;
    }

    processing::PoseFrame pose;
    if (!detector.Infer(frame, &pose, error)) {
      std::cerr << "[bhoaneyes] inference failed: " << *error << "\n";
      continue;
    }
    ++frames_seen;

    telemetry::Frame telemetry_frame;
    telemetry_frame.frame_seq = pose.frame_seq;
    telemetry_frame.capture_ts_ns = pose.capture_ts_ns;
    if (pose.detected) {
      ++frames_detected;
      telemetry_frame.bbox_confidence = pose.bbox_confidence;
      telemetry_frame.keypoints.reserve(pose.keypoints.size());
      for (const auto &keypoint : pose.keypoints) {
        telemetry_frame.keypoints.push_back(telemetry::Keypoint{
            keypoint.joint_id, keypoint.x, keypoint.y, keypoint.confidence});
      }
    }

    skeleton::telemetry::SkeletonBatch completed;
    saver.StageFrame(frame);

    if (!builder.AddFrame(telemetry_frame, &completed, error)) {
      if (!error->empty()) {
        std::cerr << "[bhoaneyes] batch error: " << *error << "\n";
      }
      continue;
    }
    bool dropped_oldest = false;

    saver.CommitBatch(completed);

    queue.Push(std::move(completed), &dropped_oldest);
    ++queued_batches;
    if (dropped_oldest) {
      ++stats->dropped;
      std::cerr << "[bhoaneyes] queue full: dropped oldest batch\n";
    }
  }

  camera.Stop();

  skeleton::telemetry::SkeletonBatch tail;
  if (builder.Flush(&tail, error)) {
    saver.CommitBatch(tail);
    queue.Push(std::move(tail));
  } else if (!error->empty()) {
    std::cerr << "non flush error: " << *error << "\n";
  }

  queue.Close();
  sender.join();

  std::string close_error;
  if (!client->CloseStream(&close_error)) {
    std::cerr << "closing error: " << close_error << "\n";
    return 1;
  }

  std::cout << "[bhoaneyes] camera stopped frames=" << frames_seen
            << " detected=" << frames_detected
            << " eos=" << (camera_eos ? "true" : "false") << "\n";
  return 0;
}

} // namespace

int main(int argc, char **argv) {
  using namespace bhoaneyes;

  Options options;
  std::string error;
  if (!ParseOptions(argc, argv, &options, &error)) {
    std::cerr << "error: " << error << "\n";
    PrintUsage();
    return 2;
  }

  common::Key private_key{};
  if (!ReadPrivateKey(options.private_key_path, &private_key, &error)) {
    std::cerr << "prvate key read error: " << error << "\n";
    return 1;
  }

  InstallSignals();

  telemetry::ClientConfig client_config;
  client_config.server_address = options.server;
  client_config.device_id = options.device_id;
  client_config.private_key = private_key;

  std::cout << std::unitbuf;

  telemetry::TelemetryClient client(client_config);
  if (!client.Connect(&error)) {
    std::cerr << "client connection error: " << error << "\n";
    return 1;
  }
  std::cout << "[bhoaneyes] handshake ok device=" << options.device_id
            << " session=" << client.session_id() << "\n";

  SendStats stats;
  int result = 0;

  if (options.keypoints_path.empty()) {
    result = RunCamera(options, &client, &stats, &error);
  } else {
    telemetry::BatchConfig batch_config = MakeBatchConfig(options, 640, 640);
    telemetry::BatchBuilder builder(batch_config);
    builder.SetSessionId(client.session_id());
    result = RunReplay(options, &client, &builder, &stats, &error);
  }

  std::cout << "[bhoaneyes] done sent=" << stats.sent
            << " persisted=" << stats.persisted
            << " rejected=" << stats.rejected
            << " dropped=" << stats.dropped.load() << "\n";
  if (result != 0)
    return result;
  return stats.rejected == 0 ? 0 : 1;
}
