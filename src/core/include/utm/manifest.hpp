/**
 * @file manifest.hpp
 * @brief SQLite index of everything in one snapshot
 *
 * Each snapshot carries its own manifest, so a backup disk is self-contained and can
 * be restored on another computer.
 */
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

namespace utm {

struct Entry {
    std::string path;           ///< Absolute original path
    char type = 'f';            ///< f = file, d = directory, l = symbolic link
    std::int64_t size = 0;
    std::int64_t mtimeNs = 0;
    std::int64_t ctimeNs = 0;
    std::uint32_t mode = 0;     ///< Permission bits only
    std::uint32_t uid = 0;
    std::uint32_t gid = 0;
    std::string hash;           ///< SHA-256 of the stored bytes
    std::int64_t storedSize = 0;
    int codec = 0;
    std::string target;         ///< Symbolic link target
    std::map<std::string, std::string> xattrs;
    bool copied = false;        ///< Stored by this snapshot rather than shared with an older one
};

class Manifest {
public:
    enum class Mode { Create, ReadOnly, Recover };
    Manifest(const std::string& file, Mode mode);
    ~Manifest();
    Manifest(const Manifest&) = delete;
    Manifest& operator=(const Manifest&) = delete;

    void add(const Entry& e);
    /// Makes everything added so far durable.
    void commit();

    std::optional<Entry> get(const std::string& path) const;
    std::vector<Entry> children(const std::string& directory) const;
    /// The entry itself and everything below it, parents before children.
    void forSubtree(const std::string& path, const std::function<void(const Entry&)>& fn) const;
    void forStoredFiles(bool copiedOnly, const std::function<void(const Entry&)>& fn) const;

private:
    struct Stmt;
    Stmt prepare(const char* sql) const;
    static Entry row(sqlite3_stmt* s);
    void exec(const char* sql);
    [[noreturn]] void fail(const std::string& what) const;

    std::string file_;
    sqlite3* db_ = nullptr;
    sqlite3_stmt* insert_ = nullptr;
    sqlite3_stmt* get_ = nullptr;
};

} // namespace utm
