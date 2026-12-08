/**
 * @file canonical.h
 * @brief Deterministic byte encodings used for Ed25519 signatures.
 */

#pragma once

#include "skeleton_telemetry.pb.h"

#include <cstdint>
#include <string>

namespace bhoaneyes::common {

/**
 * @brief Builds the canonical handshake payload.
 *
 * Format: `SKELETON-CONNECT-V1|<device_id>|<timestamp_ms>|<nonce>`.
 *
 * @param device_id Edge device UUID.
 * @param timestamp_ms Handshake wall-clock time in milliseconds.
 * @param nonce Single-use hex nonce.
 */
std::string ConnectSigningPayload(const std::string& device_id,
                                  int64_t timestamp_ms,
                                  const std::string& nonce);

/**
 * @brief Builds the canonical bytes for a batch signature.
 *
 * Protobuf serialisation is not guaranteed to be deterministic, so the batch
 * signature covers this fixed, length-prefixed encoding instead of the raw
 * wire bytes. `payload_signature` itself is excluded.
 *
 * @param batch Batch to encode.
 */
std::string BatchSigningBytes(
    const skeleton::telemetry::SkeletonBatch& batch);

} // namespace bhoaneyes::common
