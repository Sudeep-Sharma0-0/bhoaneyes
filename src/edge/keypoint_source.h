/**
 * @file keypoint_source.h
 * @brief Loads keypoint frames from a text file or stdin.
 */

#pragma once

#include "telemetry/batch_builder.h"

#include <string>
#include <vector>

namespace bhoaneyes::edge {

/**
 * @brief Loads one frame per line from @p path.
 *
 * Format:
 * @code
 * frame_seq capture_ts_ns bbox_confidence [joint_id:x:y:confidence ...]
 * @endcode
 *
 * Blank lines and lines beginning with `#` are ignored. Use `-` to read from
 * stdin. `frame_seq` values must strictly increase.
 *
 * @param path Input file path, or `-` for stdin.
 * @param frames Receives the parsed frames.
 * @param error Receives a message on parse or I/O failure.
 * @return `true` when at least one frame was loaded.
 */
bool LoadKeypointFrames(const std::string& path,
                        std::vector<telemetry::Frame>* frames,
                        std::string* error);

} // namespace bhoaneyes::edge
