/**
 * @file telemetry_service.h
 * @brief gRPC service implementing the keypoint telemetry contract.
 */

#pragma once

#include "server/batch_store.h"
#include "server/session_manager.h"

#include "skeleton_telemetry.grpc.pb.h"

#include <grpcpp/grpcpp.h>

namespace bhoaneyes::server {

/** @brief Server-side policy for batch acceptance. */
struct ServiceConfig {
  bool require_signature = true;
};

/**
 * @brief Backend RPC implementation.
 *
 * `Handshake` delegates authentication to SessionManager. Batch streams are
 * validated for session binding, field ranges, and signatures before being
 * persisted by BatchStore. Every submitted batch receives exactly one
 * `BatchAck`.
 */
class TelemetryService final
    : public skeleton::telemetry::SkeletonTelemetryService::Service {
 public:
  TelemetryService(SessionManager* sessions, BatchStore* store,
                   ServiceConfig config);

  /**
   * @brief Handles an edge handshake.
   * @param context gRPC server context.
   * @param request Signed connect request.
   * @param response Session id or rejection message.
   */
  grpc::Status Handshake(
      grpc::ServerContext* context,
      const skeleton::telemetry::ConnectRequest* request,
      skeleton::telemetry::ConnectResponse* response) override;

  /**
   * @brief Handles a bidirectional keypoint batch stream.
   *
   * Reads batches until the client half-closes, validates and persists each
   * one, and writes one acknowledgement per batch.
   *
   * @param context gRPC server context.
   * @param stream Batch reader/writer.
   */
  grpc::Status StreamKeypointBatches(
      grpc::ServerContext* context,
      grpc::ServerReaderWriter<skeleton::telemetry::BatchAck,
                               skeleton::telemetry::SkeletonBatch>* stream)
      override;

 private:
  SessionManager* sessions_;
  BatchStore* store_;
  ServiceConfig config_;
};

} // namespace bhoaneyes::server
