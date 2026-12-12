/**
 * @file session_manager.cpp
 * @brief Implementation of device authentication and sessions.
 */

#include "server/session_manager.h"

#include "common/canonical.h"
#include "common/time.h"
#include "common/uuid.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace bhoaneyes::server {
namespace {

std::string Trim(const std::string& value) {
  const size_t first = value.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  const size_t last = value.find_last_not_of(" \t\r\n");
  return value.substr(first, last - first + 1);
}

bool IsValidNonce(const std::string& nonce) {
  if (nonce.size() < 16 || nonce.size() > 128) return false;
  for (char c : nonce) {
    const bool digit = c >= '0' && c <= '9';
    const bool lower = c >= 'a' && c <= 'f';
    const bool upper = c >= 'A' && c <= 'F';
    if (!digit && !lower && !upper) return false;
  }
  return true;
}

} // namespace

bool SessionManager::LoadRegistry(const std::string& path,
                                  std::string* error) {
  std::ifstream file(path);
  if (!file) {
    *error = "cannot open device registry: " + path;
    return false;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  devices_.clear();

  std::string line;
  size_t line_number = 0;
  while (std::getline(file, line)) {
    ++line_number;
    const std::string trimmed = Trim(line);
    if (trimmed.empty() || trimmed[0] == '#') continue;

    std::istringstream stream(trimmed);
    std::string device_id;
    std::string public_key_hex;
    std::string extra;
    if (!(stream >> device_id >> public_key_hex) || (stream >> extra)) {
      *error = "invalid registry line " + std::to_string(line_number);
      return false;
    }
    if (!common::IsValidUuid(device_id)) {
      *error = "invalid device UUID on registry line " +
               std::to_string(line_number);
      return false;
    }

    common::Key key{};
    if (!common::ParsePublicKeyHex(public_key_hex, &key)) {
      *error = "invalid public key on registry line " +
               std::to_string(line_number);
      return false;
    }
    devices_[device_id] = key;
  }

  if (devices_.empty()) {
    *error = "device registry is empty: " + path;
    return false;
  }
  return true;
}

bool SessionManager::Handshake(
    const skeleton::telemetry::ConnectRequest& request,
    skeleton::telemetry::ConnectResponse* response, std::string* error) {
  if (response == nullptr || error == nullptr) return false;
  response->Clear();
  response->set_success(false);

  if (!common::IsValidUuid(request.device_id())) {
    *error = "device_id must be a UUID";
    response->set_message(*error);
    return false;
  }
  if (!IsValidNonce(request.nonce())) {
    *error = "nonce must be 16-128 hex characters";
    response->set_message(*error);
    return false;
  }
  if (request.signature().size() != common::Signature{}.size()) {
    *error = "signature must be 64 bytes";
    response->set_message(*error);
    return false;
  }

  const int64_t now_ms = common::NowMs();
  if (std::llabs(request.timestamp_ms() - now_ms) > clock_skew_ms_) {
    *error = "timestamp outside the freshness window";
    response->set_message(*error);
    return false;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  auto device = devices_.find(request.device_id());
  if (device == devices_.end()) {
    *error = "unknown device";
    response->set_message(*error);
    return false;
  }

  const std::string payload = common::ConnectSigningPayload(
      request.device_id(), request.timestamp_ms(), request.nonce());
  common::Signature signature{};
  for (size_t i = 0; i < signature.size(); ++i) {
    signature[i] = static_cast<uint8_t>(request.signature()[i]);
  }

  std::string verify_error;
  if (!common::Ed25519Verify(device->second, payload, signature,
                             &verify_error)) {
    *error = verify_error;
    response->set_message(*error);
    return false;
  }

  const std::string nonce_key = request.device_id() + "|" + request.nonce();
  if (seen_nonces_.count(nonce_key) != 0) {
    *error = "nonce already used";
    response->set_message(*error);
    return false;
  }
  seen_nonces_[nonce_key] = now_ms + 2 * clock_skew_ms_;

  // Opportunistic pruning; the map only holds recent nonces.
  for (auto it = seen_nonces_.begin(); it != seen_nonces_.end();) {
    if (it->second < now_ms) {
      it = seen_nonces_.erase(it);
    } else {
      ++it;
    }
  }

  const std::string session_id = common::GenerateUuidV7();
  sessions_[session_id] = Session{request.device_id(),
                                  now_ms + session_ttl_ms_};

  response->set_success(true);
  response->set_session_id(session_id);
  response->set_message("session established");
  return true;
}

bool SessionManager::ValidateSession(const std::string& device_id,
                                     const std::string& session_id,
                                     std::string* error) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto session = sessions_.find(session_id);
  if (session == sessions_.end()) {
    *error = "unknown session";
    return false;
  }
  if (session->second.device_id != device_id) {
    *error = "session is bound to a different device";
    return false;
  }
  if (session->second.expires_ms < common::NowMs()) {
    sessions_.erase(session);
    *error = "session expired";
    return false;
  }
  return true;
}

bool SessionManager::DevicePublicKey(const std::string& device_id,
                                     common::Key* key) const {
  std::lock_guard<std::mutex> lock(mutex_);
  auto device = devices_.find(device_id);
  if (device == devices_.end()) return false;
  *key = device->second;
  return true;
}

size_t SessionManager::session_count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return sessions_.size();
}

} // namespace bhoaneyes::server
