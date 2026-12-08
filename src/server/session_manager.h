/**
 * @file session_manager.h
 * @brief Device registry, handshake authentication, and session tracking.
 */

#pragma once

#include "common/ed25519.h"
#include "skeleton_telemetry.pb.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace bhoaneyes::server {

/**
 * @brief Authenticates edge devices and issues sessions.
 *
 * The registry maps device UUIDs to Ed25519 public keys. Handshake requests
 * are checked for signature validity, timestamp freshness, and nonce replay.
 * Sessions are bound to the device that created them.
 *
 * All public methods are thread-safe.
 */
class SessionManager {
 public:
  /**
   * @brief Loads the device registry.
   *
   * Each non-comment line has the form `<device-uuid> <public-key-hex>`.
   *
   * @param path Registry file path.
   * @param error Receives a message on failure.
   * @return `true` when at least one device was loaded.
   */
  bool LoadRegistry(const std::string& path, std::string* error);

  /**
   * @brief Validates a handshake and creates a session.
   * @param request Signed connect request.
   * @param response Receives the session id or rejection message.
   * @param error Receives the rejection reason.
   * @return `true` when the handshake succeeded.
   */
  bool Handshake(const skeleton::telemetry::ConnectRequest& request,
                 skeleton::telemetry::ConnectResponse* response,
                 std::string* error);

  /**
   * @brief Checks that a session exists and belongs to the device.
   * @param device_id Claimed device UUID.
   * @param session_id Session UUID from the handshake.
   * @param error Receives the rejection reason.
   * @return `true` when the session is valid and not expired.
   */
  bool ValidateSession(const std::string& device_id,
                       const std::string& session_id, std::string* error);

  /**
   * @brief Looks up the registered public key for a device.
   * @param device_id Device UUID.
   * @param key Receives the public key.
   * @return `true` when the device is registered.
   */
  bool DevicePublicKey(const std::string& device_id, common::Key* key) const;

  /** @brief Number of currently tracked sessions. */
  size_t session_count() const;

 private:
  struct Session {
    std::string device_id;
    int64_t expires_ms = 0;
  };

  mutable std::mutex mutex_;
  std::unordered_map<std::string, common::Key> devices_;
  std::unordered_map<std::string, Session> sessions_;
  std::unordered_map<std::string, int64_t> seen_nonces_;

  int64_t clock_skew_ms_ = 60'000;
  int64_t session_ttl_ms_ = 24LL * 60 * 60 * 1000;
};

} // namespace bhoaneyes::server
