/**
 * @file telemetry_client.cpp
 * @brief Implementation of the authenticated gRPC telemetry client.
 */

#include "telemetry/telemetry_client.h"

#include "common/canonical.h"
#include "common/hex.h"
#include "common/time.h"
#include "common/uuid.h"

#include "skeleton_telemetry.grpc.pb.h"

#include <grpcpp/grpcpp.h>

#include <chrono>
#include <mutex>
#include <thread>
#include <utility>

namespace bhoaneyes::telemetry {
namespace {

using skeleton::telemetry::BatchAck;
using skeleton::telemetry::ConnectRequest;
using skeleton::telemetry::ConnectResponse;
using skeleton::telemetry::SkeletonBatch;
using skeleton::telemetry::SkeletonTelemetryService;

template <typename Rpc> grpc::Status WithDeadline(int timeout_ms, Rpc rpc) {
  grpc::ClientContext context;
  context.set_deadline(std::chrono::system_clock::now() +
                       std::chrono::milliseconds(timeout_ms));
  return rpc(context);
}

} // namespace

struct TelemetryClient::Impl {
  ClientConfig config;
  std::shared_ptr<grpc::Channel> channel;
  std::unique_ptr<SkeletonTelemetryService::Stub> stub;
  std::unique_ptr<grpc::ClientContext> stream_context;
  std::unique_ptr<grpc::ClientReaderWriter<SkeletonBatch, BatchAck>> stream;
  std::thread ack_thread;
  std::mutex write_mutex;
  std::atomic<bool> stream_broken{false};

  explicit Impl(ClientConfig value) : config(std::move(value)) {}

  bool EnsureStub(std::string *error) {
    if (stub)
      return true;
    channel = grpc::CreateChannel(config.server_address,
                                  grpc::InsecureChannelCredentials());
    if (!channel) {
      if (error)
        *error = "cannot create gRPC channel";
      return false;
    }
    if (!channel->WaitForConnected(
            std::chrono::system_clock::now() +
            std::chrono::milliseconds(config.connect_timeout_ms))) {
      if (error)
        *error = "cannot connect to " + config.server_address;
      return false;
    }
    stub = SkeletonTelemetryService::NewStub(channel);
    if (!stub) {
      if (error)
        *error = "cannot create gRPC stub";
      return false;
    }
    return true;
  }

  bool SignBatch(SkeletonBatch *batch, std::string *error) {
    const std::string payload = common::BatchSigningBytes(*batch);
    common::Signature signature{};
    if (!common::Ed25519Sign(config.private_key, payload, &signature, error)) {
      return false;
    }
    batch->set_payload_signature(signature.data(), signature.size());
    return true;
  }
};

TelemetryClient::TelemetryClient(ClientConfig config)
    : impl_(std::make_unique<Impl>(std::move(config))) {}

TelemetryClient::~TelemetryClient() { CloseStream(nullptr); }

bool TelemetryClient::Connect(std::string *error) {
  if (error == nullptr)
    return false;
  session_id_.clear();

  if (!common::IsValidUuid(impl_->config.device_id)) {
    *error = "device_id must be a UUID";
    return false;
  }
  if (!impl_->EnsureStub(error))
    return false;

  const int64_t timestamp_ms = common::NowMs();
  const std::string nonce = common::RandomHex(16);
  if (nonce.empty()) {
    *error = "cannot generate nonce";
    return false;
  }

  const std::string payload = common::ConnectSigningPayload(
      impl_->config.device_id, timestamp_ms, nonce);
  common::Signature signature{};
  if (!common::Ed25519Sign(impl_->config.private_key, payload, &signature,
                           error)) {
    return false;
  }

  ConnectRequest request;
  request.set_device_id(impl_->config.device_id);
  request.set_timestamp_ms(timestamp_ms);
  request.set_nonce(nonce);
  request.set_signature(signature.data(), signature.size());

  ConnectResponse response;
  const grpc::Status status = WithDeadline(
      impl_->config.rpc_timeout_ms, [&](grpc::ClientContext &context) {
        return impl_->stub->Handshake(&context, request, &response);
      });
  if (!status.ok()) {
    *error = "handshake RPC failed: " + status.error_message();
    return false;
  }
  if (!response.success()) {
    *error = "handshake rejected: " + response.message();
    return false;
  }
  if (!common::IsValidUuid(response.session_id())) {
    *error = "server returned an invalid session_id";
    return false;
  }

  session_id_ = response.session_id();
  return true;
}

bool TelemetryClient::Send(SkeletonBatch *batch, AckResult *result,
                           std::string *error) {
  if (batch == nullptr || result == nullptr || error == nullptr)
    return false;
  *result = AckResult{};
  if (session_id_.empty()) {
    *error = "send requires a successful handshake";
    return false;
  }
  if (!impl_->EnsureStub(error))
    return false;

  batch->set_session_id(session_id_);
  if (impl_->config.sign_batches && !impl_->SignBatch(batch, error)) {
    return false;
  }

  grpc::ClientContext context;
  context.set_deadline(std::chrono::system_clock::now() +
                       std::chrono::milliseconds(impl_->config.rpc_timeout_ms));

  std::unique_ptr<grpc::ClientReaderWriter<SkeletonBatch, BatchAck>> stream(
      impl_->stub->StreamKeypointBatches(&context));
  if (!stream) {
    *error = "cannot open batch stream";
    return false;
  }

  if (!stream->Write(*batch)) {
    stream->WritesDone();
    const grpc::Status status = stream->Finish();
    *error = "failed to write batch: " + status.error_message();
    return false;
  }
  stream->WritesDone();

  BatchAck ack;
  if (!stream->Read(&ack)) {
    const grpc::Status status = stream->Finish();
    *error = "no acknowledgement: " + status.error_message();
    return false;
  }

  const grpc::Status status = stream->Finish();
  if (!status.ok()) {
    *error = "batch stream failed: " + status.error_message();
    return false;
  }

  result->ack = ack;
  result->success = ack.success();
  result->error = ack.error();
  return true;
}

bool TelemetryClient::OpenStream(AckCallback on_ack, std::string *error) {
  if (error != nullptr)
    return false;
  if (session_id_.empty()) {
    *error = "stream requires a successful handshake";
    return false;
  }
  if (!impl_->EnsureStub(error))
    return false;
  CloseStream(nullptr);

  impl_->stream_context.reset();
  std::make_unique<grpc::ClientContext>();
  impl_->stream =
      impl_->stub->StreamKeypointBatches(impl_->stream_context.get());

  if (!impl_->stream) {
    impl_->stream_context.reset();
    *error = "cannot open branch stream";
    return false;
  }

  impl_->stream_broken.store(false);
  impl_->ack_thread = std::thread([this, on_ack = std::move(on_ack)]() {
    BatchAck ack;
    while (impl_->stream->Read(&ack)) {
      if (on_ack) {
        AckResult result;
        result.ack = ack;
        result.success = ack.success();
        result.error = ack.error();
        on_ack(result);
      }
    }
    impl_->stream_broken.store(true);
  });
  return true;
}

bool TelemetryClient::WriteBatch(skeleton::telemetry::SkeletonBatch *batch,
                                 std::string *error) {
  if (batch == nullptr || error == nullptr)
    return false;
  if (session_id().empty()) {
    *error = "write requires a successful handshake";
    return false;
  }
  if (!impl_->stream || impl_->stream_broken.load()) {
    *error = "batch stream is not open";
    return false;
  }

  batch->set_session_id(session_id_);
  if (impl_->config.sign_batches && !impl_->SignBatch(batch, error)) {
    return false;
  }

  std::lock_guard<std::mutex> lock(impl_->write_mutex);
  if (!impl_->stream || impl_->stream_broken.load()) {
    *error = "batch stream closed";
    return false;
  }
  if (!impl_->stream->Write(*batch)) {
    *error = "failed to write batch to the stream";
    return false;
  }
  return true;
}

bool TelemetryClient::CloseStream(std::string *error) {
  if (!impl_->stream)
    return true;
  {
    std::lock_guard<std::mutex> lock(impl_->write_mutex);
    if (!impl_->stream_broken.load()) {
      impl_->stream->WritesDone();
    }
    if (impl_->ack_thread.joinable()) {
      impl_->ack_thread.join();
    }

    const grpc::Status status = impl_->stream->Finish();
    impl_->stream.reset();
    impl_->stream_context.reset();

    if (!status.ok()) {
      if (error != nullptr) {
        *error = "batch stream failed: " + status.error_message();
      }
      return false;
    }
    return true;
  }
};

} // namespace bhoaneyes::telemetry
