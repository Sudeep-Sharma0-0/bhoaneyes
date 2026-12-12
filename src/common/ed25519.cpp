/**
 * @file ed25519.cpp
 * @brief OpenSSL-backed Ed25519 operations.
 */

#include "common/ed25519.h"

#include "common/hex.h"

#include <openssl/err.h>
#include <openssl/evp.h>

#include <memory>
#include <vector>

namespace bhoaneyes::common {
namespace {

std::string OpenSslError() {
  const unsigned long code = ERR_get_error();
  if (code == 0) return "unknown OpenSSL error";
  char buffer[256];
  ERR_error_string_n(code, buffer, sizeof(buffer));
  return std::string(buffer);
}

struct PkeyDeleter {
  void operator()(EVP_PKEY* key) const { EVP_PKEY_free(key); }
};

struct CtxDeleter {
  void operator()(EVP_MD_CTX* ctx) const { EVP_MD_CTX_free(ctx); }
};

using PkeyPtr = std::unique_ptr<EVP_PKEY, PkeyDeleter>;
using CtxPtr = std::unique_ptr<EVP_MD_CTX, CtxDeleter>;

PkeyPtr MakePrivateKey(const Key& key, std::string* error) {
  ERR_clear_error();
  PkeyPtr result(EVP_PKEY_new_raw_private_key(
      EVP_PKEY_ED25519, nullptr, key.data(), key.size()));
  if (!result && error) {
    *error = "EVP_PKEY_new_raw_private_key: " + OpenSslError();
  }
  return result;
}

PkeyPtr MakePublicKey(const Key& key, std::string* error) {
  ERR_clear_error();
  PkeyPtr result(EVP_PKEY_new_raw_public_key(
      EVP_PKEY_ED25519, nullptr, key.data(), key.size()));
  if (!result && error) {
    *error = "EVP_PKEY_new_raw_public_key: " + OpenSslError();
  }
  return result;
}

} // namespace

bool GenerateEd25519KeyPair(Key* private_key, Key* public_key,
                            std::string* error) {
  if (private_key == nullptr || public_key == nullptr) return false;

  EVP_PKEY_CTX* raw = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
  if (raw == nullptr) {
    if (error) *error = "EVP_PKEY_CTX_new_id: " + OpenSslError();
    return false;
  }
  std::unique_ptr<EVP_PKEY_CTX, void (*)(EVP_PKEY_CTX*)> ctx(raw,
                                                             EVP_PKEY_CTX_free);

  EVP_PKEY* generated = nullptr;
  if (EVP_PKEY_keygen_init(raw) <= 0 ||
      EVP_PKEY_keygen(raw, &generated) <= 0) {
    if (error) *error = "Ed25519 keygen: " + OpenSslError();
    return false;
  }
  PkeyPtr key(generated);

  size_t public_size = public_key->size();
  size_t private_size = private_key->size();
  if (EVP_PKEY_get_raw_public_key(key.get(), public_key->data(), &public_size) <=
          0 ||
      public_size != public_key->size() ||
      EVP_PKEY_get_raw_private_key(key.get(), private_key->data(),
                                   &private_size) <= 0 ||
      private_size != private_key->size()) {
    if (error) *error = "EVP_PKEY_get_raw_*_key: " + OpenSslError();
    return false;
  }
  return true;
}

bool Ed25519PublicKeyFromPrivate(const Key& private_key, Key* public_key,
                                 std::string* error) {
  if (public_key == nullptr) return false;
  PkeyPtr key = MakePrivateKey(private_key, error);
  if (!key) return false;
  size_t size = public_key->size();
  if (EVP_PKEY_get_raw_public_key(key.get(), public_key->data(), &size) <= 0 ||
      size != public_key->size()) {
    if (error) *error = "EVP_PKEY_get_raw_public_key: " + OpenSslError();
    return false;
  }
  return true;
}

bool Ed25519Sign(const Key& private_key, const std::string& message,
                 Signature* signature, std::string* error) {
  if (signature == nullptr) return false;
  PkeyPtr key = MakePrivateKey(private_key, error);
  if (!key) return false;

  CtxPtr ctx(EVP_MD_CTX_new());
  if (!ctx) {
    if (error) *error = "EVP_MD_CTX_new failed";
    return false;
  }

  ERR_clear_error();
  if (EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, key.get()) <= 0) {
    if (error) *error = "EVP_DigestSignInit: " + OpenSslError();
    return false;
  }

  size_t size = signature->size();
  if (EVP_DigestSign(
          ctx.get(), signature->data(), &size,
          reinterpret_cast<const unsigned char*>(message.data()),
          message.size()) <= 0) {
    if (error) *error = "EVP_DigestSign: " + OpenSslError();
    return false;
  }
  if (size != signature->size()) {
    if (error) *error = "unexpected Ed25519 signature length";
    return false;
  }
  return true;
}

bool Ed25519Verify(const Key& public_key, const std::string& message,
                   const Signature& signature, std::string* error) {
  PkeyPtr key = MakePublicKey(public_key, error);
  if (!key) return false;

  CtxPtr ctx(EVP_MD_CTX_new());
  if (!ctx) {
    if (error) *error = "EVP_MD_CTX_new failed";
    return false;
  }

  ERR_clear_error();
  if (EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, key.get()) <=
      0) {
    if (error) *error = "EVP_DigestVerifyInit: " + OpenSslError();
    return false;
  }

  const int result = EVP_DigestVerify(
      ctx.get(), signature.data(), signature.size(),
      reinterpret_cast<const unsigned char*>(message.data()), message.size());
  if (result == 1) return true;
  if (error) {
    *error = result == 0 ? "signature verification failed"
                         : "EVP_DigestVerify: " + OpenSslError();
  }
  return false;
}

bool ParsePrivateKeyHex(const std::string& hex, Key* key) {
  if (key == nullptr) return false;
  std::vector<uint8_t> bytes;
  if (!HexDecode(hex, &bytes) || bytes.size() != key->size()) return false;
  for (size_t i = 0; i < key->size(); ++i) (*key)[i] = bytes[i];
  return true;
}

bool ParsePublicKeyHex(const std::string& hex, Key* key) {
  return ParsePrivateKeyHex(hex, key);
}

} // namespace bhoaneyes::common
