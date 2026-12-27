/**
 * @file telemetry_service.cpp
 * @brief Implementation of the backend gRPC service.
 */

#include "server/telemetry_service.h"

#include "common/canonical.h"
#include "common/ed25519.h"
#include "common/uuid.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <unordered_set>

namespace bhoaneyes::server {
namespace {

using skeleton::telemetry::BatchAck;
using skeleton::telemetry::ConnectRequest;
using skeleton::telemetry::ConnectResponse;
using skeleton::telemetry::SkeletonBatch;
using skeleton::telemetry::SkeletonFrame;

bool InUnitRange(float value) {
  return std::isfinite(value) && value >= -1e-5f && value <= 1.0f + 1e-5f;
}

bool ValidateBatch(const SkeletonBatch &batch, std::string *error) {
  if (!common::IsValidUuid(batch.device_id())) {
    *error = "device_id must be a UUID";
    return false;
  }
  if (!common::IsValidUuid(batch.session_id())) {
    *error = "session_id must be a UUID";
    return false;
  }
  if (!common::IsUuidV7(batch.batch_id())) {
    *error = "batch_id must be a UUIDv7";
    return false;
  }
  if (batch.batch_seq() < 1) {
    *error = "batch_seq must be at least 1";
    return false;
  }
  if (batch.window_start_ts_ns() <= 0 ||
      batch.window_start_ts_ns() > batch.window_end_ts_ns()) {
    *error = "invalid batch window";
    return false;
  }

  const auto &transform = batch.coord_transform();
  if (transform.norm_width() == 0 || transform.norm_height() == 0 ||
      transform.target_width() == 0 || transform.target_height() == 0) {
    *error = "invalid coordinate transform";
    return false;
  }

  if (batch.frames_size() == 0) {
    *error = "batch contains no frames";
    return false;
  }

  bool have_previous = false;
  uint64_t previous_seq = 0;

  for (const auto &frame : batch.frames()) {
    if (have_previous && frame.frame_seq() <= previous_seq) {
      *error = "frame_seq is not strictly increasing";
      return false;
    }
    have_previous = true;
    previous_seq = frame.frame_seq();

    if (frame.capture_ts_ns() < batch.window_start_ts_ns() ||
        frame.capture_ts_ns() > batch.window_end_ts_ns()) {
      *error = "frame timestamp outside the batch window";
      return false;
    }
    if (!InUnitRange(frame.bbox_confidence())) {
      *error = "bbox_confidence outside [0,1]";
      return false;
    }
    if (frame.keypoints_size() == 0 && frame.bbox_confidence() != 0.0f) {
      *error = "inconsistent detection state";
      return false;
    }
    if (frame.keypoints_size() > 0 && frame.bbox_confidence() <= 0.0f) {
      *error = "inconsistent detection state";
      return false;
    }

    std::unordered_set<uint32_t> joints;
    for (const auto &keypoint : frame.keypoints()) {
      if (keypoint.joint_id() > 16) {
        *error = "joint_id outside the COCO-17 range";
        return false;
      }
      if (!joints.insert(keypoint.joint_id()).second) {
        *error = "duplicate joint_id in a frame";
        return false;
      }
      if (!InUnitRange(keypoint.x()) || !InUnitRange(keypoint.y()) ||
          !InUnitRange(keypoint.confidence())) {
        *error = "keypoint value outside [0,1]";
        return false;
      }
    }
  }

  return true;
}

bool VerifyBatchSignature(const SkeletonBatch &batch, const common::Key &key,
                          bool required, std::string *error) {
  if (batch.payload_signature().empty()) {
    if (required) {
      *error = "signature required";
      return false;
    }
    return true;
  }
  if (batch.payload_signature().size() != common::Signature{}.size()) {
    *error = "signature must be 64 bytes";
    return false;
  }

  common::Signature signature{};
  for (size_t i = 0; i < signature.size(); ++i) {
    signature[i] = static_cast<uint8_t>(batch.payload_signature()[i]);
  }
  const std::string payload = common::BatchSigningBytes(batch);
  return common::Ed25519Verify(key, payload, signature, error);
}

} // namespace

TelemetryService::TelemetryService(SessionManager *sessions, BatchStore *store,
                                   ServiceConfig config)
    : sessions_(sessions), store_(store), config_(config) {}

grpc::Status TelemetryService::Handshake(grpc::ServerContext *,
                                         const ConnectRequest *request,
                                         ConnectResponse *response) {
  std::string error;
  if (!sessions_->Handshake(*request, response, &error)) {
    std::cerr << "[backend] handshake rejected: " << error << "\n";
    response->set_success(false);
    response->set_message(error);
    return grpc::Status::OK;
  }
  std::cout << "[backend] handshake ok device=" << request->device_id()
            << " session=" << response->session_id() << "\n";
  return grpc::Status::OK;
}

grpc::Status TelemetryService::StreamKeypointBatches(
    grpc::ServerContext *,
    grpc::ServerReaderWriter<BatchAck, SkeletonBatch> *stream) {
  SkeletonBatch batch;
  while (stream->Read(&batch)) {
    BatchAck ack;
    ack.set_device_id(batch.device_id());
    ack.set_session_id(batch.session_id());
    ack.set_batch_id(batch.batch_id());
    ack.set_success(false);

    std::string error;
    bool ok = ValidateBatch(batch, &error);
    if (ok)
      ok = sessions_->ValidateSession(batch.device_id(), batch.session_id(),
                                      &error);

    common::Key public_key{};
    if (ok && !sessions_->DevicePublicKey(batch.device_id(), &public_key)) {
      error = "device is not registered";
      ok = false;
    }
    if (ok) {
      ok = VerifyBatchSignature(batch, public_key, config_.require_signature,
                                &error);
    }

    bool duplicate = false;
    if (ok)
      ok = store_->Persist(batch, &duplicate, &error);

    if (ok) {
      ack.set_success(true);
      std::cout << "[backend] batch persisted device=" << batch.device_id()
                << " seq=" << batch.batch_seq() << " id=" << batch.batch_id()
                << " frames=" << batch.frames_size()
                << (duplicate ? " duplicate=true" : "") << "\n";
    } else {
      ack.set_error(error);
      std::cerr << "[backend] batch rejected id=" << batch.batch_id()
                << "telemetry service error=" << error << "\n";
    }

    if (!stream->Write(ack))
      break;
  }
  return grpc::Status::OK;
}

} // namespace bhoaneyes::server
