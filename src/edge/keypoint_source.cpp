/**
 * @file keypoint_source.cpp
 * @brief Implementation of the keypoint text loader.
 */

#include "edge/keypoint_source.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

namespace bhoaneyes::edge {
namespace {

std::string Trim(const std::string& value) {
  const size_t first = value.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  const size_t last = value.find_last_not_of(" \t\r\n");
  return value.substr(first, last - first + 1);
}

bool ParseFloat(const std::string& text, float* value) {
  char* end = nullptr;
  const float parsed = std::strtof(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0') return false;
  *value = parsed;
  return true;
}

bool ParseKeypoint(const std::string& token, telemetry::Keypoint* keypoint) {
  std::stringstream stream(token);
  std::string joint;
  std::string x;
  std::string y;
  std::string confidence;
  if (!std::getline(stream, joint, ':') || !std::getline(stream, x, ':') ||
      !std::getline(stream, y, ':') ||
      !std::getline(stream, confidence, ':')) {
    return false;
  }

  char* end = nullptr;
  const unsigned long joint_id = std::strtoul(joint.c_str(), &end, 10);
  if (end == joint.c_str() || *end != '\0' || joint_id > 0xffffffffUL) {
    return false;
  }

  keypoint->joint_id = static_cast<uint32_t>(joint_id);
  return ParseFloat(x, &keypoint->x) && ParseFloat(y, &keypoint->y) &&
         ParseFloat(confidence, &keypoint->confidence);
}

bool ParseFrame(const std::string& line, telemetry::Frame* frame) {
  std::istringstream stream(line);
  std::string frame_seq;
  std::string capture_ts_ns;
  std::string bbox_confidence;

  if (!(stream >> frame_seq >> capture_ts_ns >> bbox_confidence)) return false;

  char* end = nullptr;
  frame->frame_seq = std::strtoull(frame_seq.c_str(), &end, 10);
  if (end == frame_seq.c_str() || *end != '\0') return false;

  frame->capture_ts_ns = std::strtoll(capture_ts_ns.c_str(), &end, 10);
  if (end == capture_ts_ns.c_str() || *end != '\0') return false;

  if (!ParseFloat(bbox_confidence, &frame->bbox_confidence)) return false;

  std::string token;
  while (stream >> token) {
    telemetry::Keypoint keypoint;
    if (!ParseKeypoint(token, &keypoint)) return false;
    frame->keypoints.push_back(keypoint);
  }
  return true;
}

} // namespace

bool LoadKeypointFrames(const std::string& path,
                        std::vector<telemetry::Frame>* frames,
                        std::string* error) {
  if (frames == nullptr || error == nullptr) return false;
  frames->clear();

  std::ifstream file;
  std::istream* input = nullptr;
  if (path == "-") {
    input = &std::cin;
  } else {
    file.open(path);
    if (!file) {
      *error = "cannot open keypoint file: " + path;
      return false;
    }
    input = &file;
  }

  std::string line;
  size_t line_number = 0;
  uint64_t previous_seq = 0;
  bool have_previous = false;

  while (std::getline(*input, line)) {
    ++line_number;
    const std::string trimmed = Trim(line);
    if (trimmed.empty() || trimmed[0] == '#') continue;

    telemetry::Frame frame;
    if (!ParseFrame(trimmed, &frame)) {
      *error = "invalid frame on line " + std::to_string(line_number) + ": " +
               trimmed;
      return false;
    }
    if (have_previous && frame.frame_seq <= previous_seq) {
      *error = "frame_seq must increase at line " +
               std::to_string(line_number);
      return false;
    }
    previous_seq = frame.frame_seq;
    have_previous = true;
    frames->push_back(frame);
  }

  if (frames->empty()) {
    *error = "keypoint file contains no frames: " + path;
    return false;
  }
  return true;
}

} // namespace bhoaneyes::edge
