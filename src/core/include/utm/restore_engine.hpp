/**
 * @file restore_engine.hpp
 * @brief Brings files back from a snapshot
 */
#pragma once

#include "utm/backup_engine.hpp"
#include "utm/codec.hpp"

namespace utm {

enum class Conflict {
    Skip,      ///< Keep the existing file
    Overwrite, ///< Replace it
    Rename     ///< Keep both: the restored copy gets a new name
};

struct RestoreRequest {
    std::vector<std::string> paths; ///< Original absolute paths; folders include their contents
    std::string targetPath;         ///< Empty = original location
    Conflict conflict = Conflict::Rename;
};

/// key may be null for unencrypted snapshots. Every file is checked against its checksum
/// before it replaces anything.
Json restore(const Store& store, const Snapshot& snapshot, const RestoreRequest& request, const MasterKey* key,
             const ProgressFn& onProgress);

} // namespace utm
