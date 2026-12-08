/**
 * @file batch_store.h
 * @brief Idempotent SQLite persistence for keypoint batches.
 */

#pragma once

#include "skeleton_telemetry.pb.h"

#include <mutex>
#include <string>

struct sqlite3;
struct sqlite3_stmt;

namespace bhoaneyes::server {

/**
 * @brief Stores received batches in SQLite using WAL mode.
 *
 * Each row keeps structured batch metadata plus the full serialised
 * `SkeletonBatch` payload. Inserts use `ON CONFLICT(batch_id) DO NOTHING`, so
 * retries are idempotent. A unique index on
 * `(device_id, session_id, batch_seq)` guards logical duplicates.
 *
 * All public methods are thread-safe.
 */
class BatchStore {
 public:
  explicit BatchStore(std::string path);
  ~BatchStore();

  BatchStore(const BatchStore&) = delete;
  BatchStore& operator=(const BatchStore&) = delete;

  /**
   * @brief Opens the database and creates the schema if needed.
   * @param error Receives a message on failure.
   * @return `true` on success.
   */
  bool Open(std::string* error);

  /** @brief Releases the SQLite connection and prepared statement. */
  void Close();

  /**
   * @brief Persists one batch.
   * @param batch Validated, signature-checked batch.
   * @param duplicate Set to `true` when the batch id already existed.
   * @param error Receives a message on failure.
   * @return `true` when the batch is stored or already present.
   */
  bool Persist(const skeleton::telemetry::SkeletonBatch& batch,
               bool* duplicate, std::string* error);

  /** @brief Number of newly inserted batches since startup. */
  size_t persisted_count() const;

 private:
  std::string path_;
  sqlite3* database_ = nullptr;
  sqlite3_stmt* insert_ = nullptr;
  mutable std::mutex mutex_;
  size_t persisted_ = 0;
};

} // namespace bhoaneyes::server
