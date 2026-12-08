/**
 * @file batch_store.cpp
 * @brief Implementation of SQLite batch persistence.
 */

#include "server/batch_store.h"

#include "common/time.h"

#include <sqlite3.h>

#include <filesystem>
#include <utility>

namespace bhoaneyes::server {
namespace {

constexpr char kSchema[] = R"sql(
CREATE TABLE IF NOT EXISTS batches (
    batch_id              TEXT PRIMARY KEY,
    device_id             TEXT NOT NULL,
    session_id            TEXT NOT NULL,
    batch_seq             INTEGER NOT NULL,
    window_start_ts_ns    INTEGER NOT NULL,
    window_end_ts_ns      INTEGER NOT NULL,
    transform_norm_w      INTEGER NOT NULL,
    transform_norm_h      INTEGER NOT NULL,
    transform_target_w    INTEGER NOT NULL,
    transform_target_h    INTEGER NOT NULL,
    transform_letterboxed INTEGER NOT NULL,
    created_at_ms         INTEGER NOT NULL,
    payload               BLOB NOT NULL
);

CREATE UNIQUE INDEX IF NOT EXISTS ux_batches_identity
    ON batches(device_id, session_id, batch_seq);

CREATE INDEX IF NOT EXISTS ix_batches_device_window
    ON batches(device_id, window_start_ts_ns);

CREATE INDEX IF NOT EXISTS ix_batches_created
    ON batches(created_at_ms);
)sql";

constexpr char kInsert[] = R"sql(
INSERT INTO batches (
    batch_id, device_id, session_id, batch_seq,
    window_start_ts_ns, window_end_ts_ns,
    transform_norm_w, transform_norm_h,
    transform_target_w, transform_target_h,
    transform_letterboxed, created_at_ms, payload
) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)
ON CONFLICT(batch_id) DO NOTHING;
)sql";

bool Exec(sqlite3* database, const char* sql, std::string* error) {
  char* message = nullptr;
  if (sqlite3_exec(database, sql, nullptr, nullptr, &message) != SQLITE_OK) {
    *error = message != nullptr ? message : "sqlite error";
    sqlite3_free(message);
    return false;
  }
  return true;
}

} // namespace

BatchStore::BatchStore(std::string path) : path_(std::move(path)) {}

BatchStore::~BatchStore() { Close(); }

bool BatchStore::Open(std::string* error) {
  if (error == nullptr) return false;

  std::error_code ignored;
  const std::filesystem::path path(path_);
  if (path.has_parent_path()) {
    std::filesystem::create_directories(path.parent_path(), ignored);
  }

  const int flags =
      SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
  if (sqlite3_open_v2(path_.c_str(), &database_, flags, nullptr) != SQLITE_OK) {
    *error = database_ != nullptr ? sqlite3_errmsg(database_)
                                  : "cannot open database";
    Close();
    return false;
  }

  if (!Exec(database_, "PRAGMA journal_mode=WAL;", error)) return false;
  if (!Exec(database_, "PRAGMA synchronous=NORMAL;", error)) return false;
  if (!Exec(database_, kSchema, error)) return false;

  if (sqlite3_prepare_v2(database_, kInsert, -1, &insert_, nullptr) !=
      SQLITE_OK) {
    *error = sqlite3_errmsg(database_);
    return false;
  }
  return true;
}

void BatchStore::Close() {
  if (insert_ != nullptr) {
    sqlite3_finalize(insert_);
    insert_ = nullptr;
  }
  if (database_ != nullptr) {
    sqlite3_close(database_);
    database_ = nullptr;
  }
}

bool BatchStore::Persist(const skeleton::telemetry::SkeletonBatch& batch,
                         bool* duplicate, std::string* error) {
  if (duplicate == nullptr || error == nullptr) return false;

  std::string payload;
  if (!batch.SerializeToString(&payload)) {
    *error = "cannot serialise batch";
    return false;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  if (insert_ == nullptr) {
    *error = "database is not open";
    return false;
  }

  sqlite3_reset(insert_);
  sqlite3_clear_bindings(insert_);

  const auto& transform = batch.coord_transform();
  sqlite3_bind_text(insert_, 1, batch.batch_id().c_str(), -1,
                    SQLITE_TRANSIENT);
  sqlite3_bind_text(insert_, 2, batch.device_id().c_str(), -1,
                    SQLITE_TRANSIENT);
  sqlite3_bind_text(insert_, 3, batch.session_id().c_str(), -1,
                    SQLITE_TRANSIENT);
  sqlite3_bind_int64(insert_, 4, static_cast<sqlite3_int64>(batch.batch_seq()));
  sqlite3_bind_int64(insert_, 5, batch.window_start_ts_ns());
  sqlite3_bind_int64(insert_, 6, batch.window_end_ts_ns());
  sqlite3_bind_int64(insert_, 7, transform.norm_width());
  sqlite3_bind_int64(insert_, 8, transform.norm_height());
  sqlite3_bind_int64(insert_, 9, transform.target_width());
  sqlite3_bind_int64(insert_, 10, transform.target_height());
  sqlite3_bind_int(insert_, 11, transform.letterboxed() ? 1 : 0);
  sqlite3_bind_int64(insert_, 12, common::NowMs());
  sqlite3_bind_blob(insert_, 13, payload.data(),
                    static_cast<int>(payload.size()), SQLITE_TRANSIENT);

  const int step = sqlite3_step(insert_);
  if (step != SQLITE_DONE) {
    *error = sqlite3_errmsg(database_);
    return false;
  }

  *duplicate = sqlite3_changes(database_) == 0;
  if (!*duplicate) ++persisted_;
  return true;
}

size_t BatchStore::persisted_count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return persisted_;
}

} // namespace bhoaneyes::server
