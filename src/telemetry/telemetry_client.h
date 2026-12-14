/**
 * @file telemetry_client.h
 * @brief gRPC client for handshake and keypoint batch streaming.
 */

#pragma once

#include "common/ed25519.h"
#include "skeleton_telemetry.pb.h"

#include <memory>
#include <string>

namespace grpc {
class Channel;
}

namespace bhoaneyes::telemetry {

/** @brief Connection and identity settings for the edge client. */
struct ClientConfig {
  std::string server_address = "127.0.0.1:50051";
  std::string device_id;
  common::Key private_key{};
  int connect_timeout_ms = 5000;
  int rpc_timeout_ms = 5000;
  bool sign_batches = true;
};

/** @brief Outcome of one batch submission. */
struct AckResult {
  bool success = false;
  std::string error;
  skeleton::telemetry::BatchAck ack;
};

/**
 * @brief Authenticated telemetry client.
 *
 * `Connect()` performs the Ed25519 handshake and stores a session id.
 * `Send()` signs one batch and streams it synchronously, waiting for the
 * backend acknowledgement before returning.
 *
 * This class is not thread-safe. A single instance is intended to be used by
 * one sending thread.
 */
class TelemetryClient {
public:
  explicit TelemetryClient(ClientConfig config);
  ~TelemetryClient();

  TelemetryClient(const TelemetryClient &) = delete;
  TelemetryClient &operator=(const TelemetryClient &) = delete;

  /**
   * @brief Authenticates with the backend.
   * @param error Receives the failure reason when the handshake is rejected.
   * @return `true` when a session was established.
   */
  bool Connect(std::string *error);

  /** @brief Session id returned by the last successful handshake. */
  const std::string &session_id() const { return session_id_; }

  /**
   * @brief Signs and sends one batch, then waits for its acknowledgement.
   * @param batch Batch to send. Its session id is overwritten with the
   *        current session.
   * @param result Receives the acknowledgement.
   * @param error Receives a transport or signing error.
   * @return `true` when an acknowledgement was received; inspect
   *         `result.success` for the backend decision.
   */
  bool Send(skeleton::telemetry::SkeletonBatch *batch, AckResult *result,
            std::string *error);
  using AckCallback = std::function<void(const AckResult &)>;
  bool OpenStream(AckCallback on_ack, std::string *error);
  bool WriteBatch(skeleton::telemetry::SkeletonBatch *batch,
                  std::string *error);
  bool CloseStream(std::string *error = nullptr);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::string session_id_;
};

} // namespace bhoaneyes::telemetry
