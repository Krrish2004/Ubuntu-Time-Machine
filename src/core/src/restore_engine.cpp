#include "utm/restore_engine.hpp"
#include "utm/logging.hpp"
#include "utm/manifest.hpp"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <sys/xattr.h>
#include <unistd.h>

namespace utm {
namespace {

using Clock = std::chrono::steady_clock;

bool exists(const std::string& path, struct stat& st) { return ::lstat(path.c_str(), &st) == 0; }

timespec toTimespec(std::int64_t ns) {
    std::int64_t s = ns / 1000000000, r = ns % 1000000000;
    if (r < 0) {
        r += 1000000000;
        --s;
    }
    return {static_cast<time_t>(s), static_cast<long>(r)};
}

/// Owner, extended attributes, permissions, times. Best effort: a normal user cannot
/// give files away, and not every file system supports attributes.
void applyMetadata(const std::string& path, const Entry& e) {
    const bool owned = ::lchown(path.c_str(), e.uid, e.gid) == 0;
    auto isAcl = [](const std::string& n) { return n.rfind("system.posix_acl_", 0) == 0; };
    for (const auto& [k, v] : e.xattrs)
        if (!isAcl(k)) ::lsetxattr(path.c_str(), k.c_str(), v.data(), v.size(), 0);
    if (e.type != 'l') {
        // Without the original owner, set-user-id bits would mean something else.
        ::chmod(path.c_str(), owned ? e.mode : e.mode & 01777);
        for (const auto& [k, v] : e.xattrs)
            if (isAcl(k)) ::lsetxattr(path.c_str(), k.c_str(), v.data(), v.size(), 0);
    }
    const timespec t[2] = {toTimespec(e.mtimeNs), toTimespec(e.mtimeNs)};
    ::utimensat(AT_FDCWD, path.c_str(), t, AT_SYMLINK_NOFOLLOW);
}

class Restore {
public:
    Restore(const Snapshot& s, const RestoreRequest& r, const MasterKey* key, const ProgressFn& cb)
        : snapshot_(s), request_(r), key_(key), callback_(cb), manifest_(s.manifestPath(), Manifest::Mode::ReadOnly) {
        char stamp[32];
        std::tm tm{};
        localtime_r(&s.time, &tm);
        std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H.%M.%S", &tm);
        suffix_ = std::string(" (backup ") + stamp + ")";
    }

    Json run() {
        if (request_.paths.empty()) throw Error("Nothing selected to restore");
        std::vector<std::string> roots;
        for (const auto& raw : request_.paths) {
            const std::string p = normalizePath(raw);
            if (!manifest_.get(p)) throw Error("Not in this backup: " + p);
            roots.push_back(p);
        }
        progress_.phase = "restoring";
        for (const auto& root : roots)
            manifest_.forSubtree(root, [&](const Entry& e) {
                if (e.type != 'f') return;
                ++progress_.totalFiles;
                progress_.totalBytes += e.size;
            });
        report(true);

        std::string target;
        if (!request_.targetPath.empty()) {
            target = normalizePath(request_.targetPath);
            makeDirs(target, 0755);
        }
        for (const auto& root : roots) {
            root_ = root;
            // Into another folder, a selected item arrives under its own name.
            base_ = target.empty() ? "" : root == "/" ? target : joinPath(target, baseName(root));
            if (target.empty()) makeParents(root);
            // Links go last so that nothing is ever written through a restored link.
            manifest_.forSubtree(root, [&](const Entry& e) { if (e.type != 'l') one(e); });
            manifest_.forSubtree(root, [&](const Entry& e) { if (e.type == 'l') one(e); });
        }
        // Folder times and permissions last, deepest first, so filling them does not undo it.
        for (auto it = folders_.rbegin(); it != folders_.rend(); ++it) applyMetadata(it->first, it->second);
        report(true);
        return Json{{"status", problems_.count ? "partial" : "success"}, {"restoredFiles", restored_},
                    {"restoredSize", progress_.bytes}, {"skippedFiles", skipped_},
                    {"errorCount", problems_.count}, {"errors", problems_.messages}};
    }

private:
    void report(bool force = false) {
        if (g_stop) throw Cancelled();
        const auto now = Clock::now();
        if (!callback_ || (!force && now - last_ < std::chrono::milliseconds(300))) return;
        last_ = now;
        callback_(progress_);
    }

    std::string destination(const Entry& e) const {
        if (base_.empty()) return e.path;
        const std::string rest = root_ == "/" ? (e.path == "/" ? "" : e.path) : e.path.substr(root_.size());
        return base_ + rest;
    }

    void makeParents(const std::string& path) {
        const std::string parent = parentPath(path);
        struct stat st{};
        if (parent.empty() || ::stat(parent.c_str(), &st) == 0) return;
        makeParents(parent);
        if (::mkdir(parent.c_str(), 0700) != 0) throw SysError("Cannot create folder " + parent, errno);
        if (const auto e = manifest_.get(parent)) folders_.emplace_back(parent, *e);
    }

    void one(const Entry& e) {
        report();
        const std::string to = destination(e);
        if (!blocked_.empty() && isWithin(to, blocked_)) {
            if (e.type == 'f') ++skipped_;
            return;
        }
        try {
            if (e.type == 'd') folder(e, to);
            else item(e, to);
        } catch (const Cancelled&) {
            throw;
        } catch (const std::exception& ex) {
            const auto* sys = dynamic_cast<const SysError*>(&ex);
            if (sys && (sys->code == ENOSPC || sys->code == EDQUOT)) throw Error("The disk is full");
            problems_.add("Could not restore " + e.path + ": " + ex.what());
            if (e.type == 'd') blocked_ = to; // Do not repeat the error for everything inside.
        }
    }

    void folder(const Entry& e, const std::string& to) {
        struct stat st{};
        if (exists(to, st)) {
            // A link to a folder is accepted only as an original location the user set up.
            if (S_ISLNK(st.st_mode) && base_.empty() && ::stat(to.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) return;
            if (!S_ISDIR(st.st_mode)) throw Error("a file with this name is in the way");
            if (request_.conflict == Conflict::Overwrite) folders_.emplace_back(to, e);
            return;
        }
        if (::mkdir(to.c_str(), 0700) != 0) throw SysError("cannot create folder", errno);
        folders_.emplace_back(to, e);
    }

    void item(const Entry& e, std::string to) {
        struct stat st{};
        if (exists(to, st)) {
            if (request_.conflict == Conflict::Skip) {
                if (e.type == 'f') {
                    ++skipped_;
                    ++progress_.files;
                    progress_.totalBytes -= e.size;
                }
                return;
            }
            if (request_.conflict == Conflict::Rename) to = freeName(to);
            else if (S_ISDIR(st.st_mode)) throw Error("a folder with this name is in the way");
        }
        const std::string tmp = parentPath(to) + "/.utm-restore-" + randomHex(6);
        try {
            if (e.type == 'l') {
                if (::symlink(e.target.c_str(), tmp.c_str()) != 0) throw SysError("cannot create link", errno);
            } else {
                progress_.currentFile = e.path;
                Fd src(::open(snapshot_.dataPath(e.path).c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
                if (!src) throw SysError("cannot open the stored file", errno);
                Fd dst(::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
                if (!dst) throw SysError("cannot create file", errno);
                decodeFile(src.get(), dst.get(), e.codec, key_, e.hash, e.size, [&](std::int64_t n) {
                    progress_.bytes += n;
                    report();
                });
                if (::fsync(dst.get()) != 0) throw SysError("cannot write file", errno);
            }
            applyMetadata(tmp, e);
            if (::rename(tmp.c_str(), to.c_str()) != 0) throw SysError("cannot put the file in place", errno);
        } catch (...) {
            ::unlink(tmp.c_str());
            throw;
        }
        if (e.type == 'f') {
            ++restored_;
            ++progress_.files;
        }
    }

    /// "report.pdf" -> "report (backup 2025-01-31 10.00.00).pdf"
    std::string freeName(const std::string& path) const {
        const std::string dir = parentPath(path), name = baseName(path);
        const size_t dot = name.rfind('.');
        const bool ext = dot != std::string::npos && dot > 0;
        const std::string stem = ext ? name.substr(0, dot) : name, tail = ext ? name.substr(dot) : "";
        struct stat st{};
        for (int i = 1;; ++i) {
            const std::string candidate = joinPath(dir, stem + suffix_ + (i > 1 ? " " + std::to_string(i) : "") + tail);
            if (!exists(candidate, st)) return candidate;
        }
    }

    const Snapshot& snapshot_;
    const RestoreRequest& request_;
    const MasterKey* key_;
    ProgressFn callback_;
    Manifest manifest_;
    std::string root_, base_, suffix_, blocked_;
    std::vector<std::pair<std::string, Entry>> folders_;
    Progress progress_;
    Problems problems_;
    std::int64_t restored_ = 0, skipped_ = 0;
    Clock::time_point last_{};
};

} // namespace

Json restore(const Store& store, const Snapshot& snapshot, const RestoreRequest& request, const MasterKey* key,
             const ProgressFn& onProgress) {
    ReadGuard guard(store);
    Json result = Restore(snapshot, request, key, onProgress).run();
    log::info("Restored " + std::to_string(result["restoredFiles"].get<long>()) + " files from " + snapshot.name);
    return result;
}

} // namespace utm
