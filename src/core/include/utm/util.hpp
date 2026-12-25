/**
 * @file util.hpp
 * @brief Small shared helpers: errors, file descriptors, hashing, time and paths
 */
#pragma once

#include <cstdint>
#include <ctime>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <vector>

namespace utm {

/// Any failure that should be reported to the user as a message.
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};
/// An error caused by a failed system call; keeps errno so callers can react to ENOSPC etc.
struct SysError : Error {
    int code;
    SysError(const std::string& what, int err);
};
/// Raised when the user cancels a running operation.
struct Cancelled : Error {
    Cancelled() : Error("Cancelled") {}
};

/// Owning file descriptor.
class Fd {
public:
    explicit Fd(int fd = -1) : fd_(fd) {}
    ~Fd() { reset(); }
    Fd(Fd&& o) noexcept : fd_(o.fd_) { o.fd_ = -1; }
    Fd& operator=(Fd&& o) noexcept;
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return fd_; }
    explicit operator bool() const { return fd_ >= 0; }
    void reset();

private:
    int fd_;
};

std::string toHex(const unsigned char* data, size_t len);
std::vector<unsigned char> fromHex(const std::string& hex);
std::string randomHex(size_t bytes);

/// Snapshot names are UTC (YYYYMMDD-HHMMSSZ) so they never repeat or reorder across DST.
std::string formatSnapshotName(std::time_t t);
/// Returns -1 if the name is not a snapshot name.
std::time_t parseSnapshotName(const std::string& name);
std::string formatIso(std::time_t t);

inline std::int64_t mtimeNs(const struct stat& st) {
    return static_cast<std::int64_t>(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
}
inline std::int64_t ctimeNs(const struct stat& st) {
    return static_cast<std::int64_t>(st.st_ctim.tv_sec) * 1000000000 + st.st_ctim.tv_nsec;
}

std::string parentPath(const std::string& absPath); ///< "/a/b" -> "/a"; "/a" -> "/"; "/" -> ""
std::string baseName(const std::string& absPath);
std::string joinPath(const std::string& dir, std::string_view name);
/// True when path == root or path is below root (component-wise, not a string prefix).
bool isWithin(const std::string& path, const std::string& root);
/// Collapses "//", "." and trailing "/". Throws on relative paths and "..".
std::string normalizePath(const std::string& path);

std::string readFile(const std::string& path);
/// Writes to a temporary file, fsyncs and renames, so readers never see a partial file.
void writeFileAtomic(const std::string& path, const std::string& content, mode_t mode = 0600);
void makeDirs(const std::string& path, mode_t mode = 0700);
void writeAll(int fd, const void* data, size_t len, const std::string& what);

} // namespace utm
