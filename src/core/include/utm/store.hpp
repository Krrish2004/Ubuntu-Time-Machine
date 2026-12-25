/**
 * @file store.hpp
 * @brief The snapshots of one profile on its backup disk
 *
 *   <destination>/ubuntu-time-machine/destination.json          identity of the disk
 *   <destination>/ubuntu-time-machine/<profile>/<name>/          a finished snapshot
 *       info.json, manifest.db, data/<original absolute path>
 *   <destination>/ubuntu-time-machine/<profile>/<name>.inprogress  running or interrupted
 *   <destination>/ubuntu-time-machine/<profile>/<name>.deleting    being removed
 *   <destination>/ubuntu-time-machine/<profile>/latest             symlink to the newest
 */
#pragma once

#include "utm/config.hpp"
#include "utm/util.hpp"

#include <functional>
#include <string>
#include <vector>

namespace utm {

struct Snapshot {
    std::string name;
    std::time_t time = 0;
    std::string path;
    std::string dataPath(const std::string& original) const { return path + "/data" + (original == "/" ? "" : original); }
    std::string manifestPath() const { return path + "/manifest.db"; }
    Json info() const;
};

struct DiskSpace {
    std::uint64_t total = 0;
    std::uint64_t free = 0; ///< Available to the current user
};
DiskSpace diskSpace(const std::string& path);

class Store {
public:
    Store(const Profile& profile);

    const std::string& root() const { return root_; }
    std::string keyInfoPath() const { return root_ + "/encryption.json"; }
    std::string recheckFlag() const { return root_ + "/recheck"; }

    /// Is the disk this profile was bound to present? Fills reason when it is not.
    static bool connected(const Profile& p, const ProfileState& s, std::string* reason = nullptr);
    /// Verifies the disk, or on first use records its identity in the state. Creates root().
    void bind(Config& config);

    std::vector<Snapshot> list() const;        ///< Finished snapshots, oldest first
    std::vector<Snapshot> interrupted() const; ///< Unfinished ones, oldest first
    Snapshot require(const std::string& name) const;
    Snapshot begin(std::time_t now);
    void finish(Snapshot& s);
    /// Returns false when a restore is reading from this profile.
    bool remove(const Snapshot& s);
    void removeLeftovers();

private:
    std::vector<Snapshot> scan(const std::string& suffix) const;
    void updateLatest() const;
    std::string destination_, id_, root_;
};

/// Holds off deletion of snapshots while they are being read.
class ReadGuard {
public:
    explicit ReadGuard(const Store& store);

private:
    Fd fd_;
};

/// The snapshots the retention policy no longer needs. Everything from the keepHourly hours
/// before the newest snapshot is kept; then the newest backup of each of the most recent N
/// days, weeks, months and years that have one. The newest snapshot is always kept.
std::vector<std::time_t> expired(std::vector<std::time_t> times, const Retention& r);

/// "<profile>@<snapshot>"
std::string backupId(const std::string& profile, const std::string& snapshot);
std::pair<std::string, std::string> parseBackupId(const std::string& id);

} // namespace utm
