/**
 * @file ed25519.h
 * @brief Ed25519 key generation, signing, and verification.
 */

#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace bhoaneyes::common {

/** @brief A raw 32-byte Ed25519 key. */
using Key = std::array<uint8_t, 32>;

/** @brief A raw 64-byte Ed25519 signature. */
using Signature = std::array<uint8_t, 64>;

/**
 * @brief Generates an Ed25519 key pair.
 * @param private_key Receives the 32-byte private key.
 * @param public_key Receives the 32-byte public key.
 * @param error Optional error detail on failure.
 * @return `true` on success.
 */
bool GenerateEd25519KeyPair(Key* private_key, Key* public_key,
                            std::string* error);

/**
 * @brief Derives the public key from a private key.
 * @param private_key 32-byte private key.
 * @param public_key Receives the 32-byte public key.
 * @param error Optional error detail on failure.
 * @return `true` on success.
 */
bool Ed25519PublicKeyFromPrivate(const Key& private_key, Key* public_key,
                                 std::string* error);

/**
 * @brief Signs a message.
 * @param private_key 32-byte private key.
 * @param message Bytes to sign.
 * @param signature Receives the 64-byte signature.
 * @param error Optional error detail on failure.
 * @return `true` on success.
 */
bool Ed25519Sign(const Key& private_key, const std::string& message,
                 Signature* signature, std::string* error);

/**
 * @brief Verifies a message signature.
 * @param public_key 32-byte public key.
 * @param message Signed bytes.
 * @param signature 64-byte signature.
 * @param error Optional error detail on failure.
 * @return `true` when the signature is valid.
 */
bool Ed25519Verify(const Key& public_key, const std::string& message,
                   const Signature& signature, std::string* error);

/**
 * @brief Parses a 64-character hex private key.
 */
bool ParsePrivateKeyHex(const std::string& hex, Key* key);

/**
 * @brief Parses a 64-character hex public key.
 */
bool ParsePublicKeyHex(const std::string& hex, Key* key);

} // namespace bhoaneyes::common
