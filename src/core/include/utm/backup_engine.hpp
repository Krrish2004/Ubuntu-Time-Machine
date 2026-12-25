/**
 * @file backup_engine.hpp
 * @brief Creates, verifies and prunes snapshots
 *
 * A backup is written to a ".inprogress" folder and renamed when complete, so a
 * snapshot that is listed is always whole. Unchanged files are hard links to the
 * previous snapshot. An interrupted backup is kept and used as an additional link
 * source, so the next run continues where it stopped.
 */
#pragma once

#include "utm/config.hpp"
#include "utm/store.hpp"

#include <atomic>
#include <functional>

namespace utm {

struct Progress {
    std::string phase;           ///< scanning | copying | verifying | restoring
    std::string currentFile;
    std::int64_t files = 0, totalFiles = 0;
    std::int64_t bytes = 0, totalBytes = 0;
};
void to_json(Json& j, const Progress& p);
using ProgressFn = std::function<void(const Progress&)>;

/// Collects per-file problems that do not stop the whole operation.
struct Problems {
    std::int64_t count = 0;
    std::vector<std::string> messages; ///< The first 200
    void add(const std::string& m);
};

/// Decides what is left out of a backup.
class Excluder {
public:
    Excluder(const Profile& p);
    /// st is the lstat() result of path.
    bool excluded(const std::string& path, const struct stat& st) const;
    static bool hasExcludeAttribute(const std::string& path);
    static void setExcludeAttribute(const std::string& path, bool exclude);

private:
    std::vector<std::string> patterns_;
    std::string storeRoot_;
    bool standard_;
};

/// Exclusive right to run a backup for a profile; also publishes its progress.
class RunLock {
public:
    RunLock(const Config& config, const std::string& profileId);
    ~RunLock();
    void publish(const Json& status);
    bool cancelRequested() const;

    static bool isRunning(const Config& config, const std::string& profileId);
    static Json status(const Config& config, const std::string& profileId); ///< null when not running
    static bool requestCancel(const Config& config, const std::string& profileId);

private:
    std::string status_, cancel_;
    Fd fd_;
};

struct BackupOptions {
    bool full = false;    ///< Copy everything again instead of linking unchanged files
    bool dryRun = false;  ///< Only count
};

extern std::atomic<bool> g_stop; ///< Set by SIGINT/SIGTERM

/// Runs a backup to completion. Returns its info; "status" is "success" or "partial"
/// (some files could not be read). Throws Error or Cancelled when there is no new snapshot.
Json runBackup(Config& config, const Profile& profile, const BackupOptions& options, const ProgressFn& onProgress);

/// Compares every stored file with its checksum. Returns {files, bytes, damaged[]}.
/// Damage makes the next backup re-check everything it would otherwise link.
Json verifySnapshot(const Store& store, const Snapshot& snapshot, const ProgressFn& onProgress);

/// Applies the retention policy; returns the names of the deleted snapshots.
std::vector<std::string> prune(Store& store, const Retention& retention, bool dryRun);

} // namespace utm
