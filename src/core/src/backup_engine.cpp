#include "utm/backup_engine.hpp"
#include "utm/codec.hpp"
#include "utm/logging.hpp"
#include "utm/manifest.hpp"
#include "utm/util.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <fnmatch.h>
#include <memory>
#include <sys/file.h>
#include <sys/xattr.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace utm {

std::atomic<bool> g_stop{false};

void to_json(Json& j, const Progress& p) {
    const double pct = p.totalBytes > 0 ? 100.0 * static_cast<double>(p.bytes) / static_cast<double>(p.totalBytes)
                       : p.totalFiles > 0 ? 100.0 * static_cast<double>(p.files) / static_cast<double>(p.totalFiles) : 0;
    j = Json{{"phase", p.phase}, {"currentFile", p.currentFile}, {"processedFiles", p.files}, {"totalFiles", p.totalFiles},
             {"processedBytes", p.bytes}, {"totalBytes", p.totalBytes}, {"percentComplete", std::min(pct, 100.0)}};
}

void Problems::add(const std::string& m) {
    ++count;
    if (messages.size() < 200) messages.push_back(m);
    log::warn(m);
}

// ---------------------------------------------------------------- exclusions

namespace {
// freedesktop.org convention, also honoured by other Linux backup tools.
constexpr const char* kExcludeAttr = "user.xdg.robots.backup";

const char* const kStandardPaths[] = {"/proc", "/sys", "/dev", "/run", "/tmp", "/var/tmp", "/var/cache", "/var/run",
                                      "/var/lock", "/media", "/mnt", "/lost+found", "/swapfile", "/swap.img", "/snap"};

bool isCacheDir(const std::string& path) { // https://bford.info/cachedir/
    Fd fd(::open((path + "/CACHEDIR.TAG").c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    char buf[43];
    return fd && ::read(fd.get(), buf, sizeof buf) == sizeof buf &&
           std::memcmp(buf, "Signature: 8a477f597d28d172789f06886806bc55", sizeof buf) == 0;
}
} // namespace

Excluder::Excluder(const Profile& p)
    : patterns_(p.excludePatterns), storeRoot_(joinPath(p.destinationPath, "ubuntu-time-machine")),
      standard_(p.useStandardExclusions) {
    for (auto& pat : patterns_)
        while (pat.size() > 1 && pat.back() == '/') pat.pop_back();
}

bool Excluder::hasExcludeAttribute(const std::string& path) {
    char v[8];
    const ssize_t n = ::lgetxattr(path.c_str(), kExcludeAttr, v, sizeof v);
    return n == 5 && std::memcmp(v, "false", 5) == 0;
}

void Excluder::setExcludeAttribute(const std::string& path, bool exclude) {
    const int rc = exclude ? ::lsetxattr(path.c_str(), kExcludeAttr, "false", 5, 0) : ::lremovexattr(path.c_str(), kExcludeAttr);
    if (rc != 0 && !(errno == ENODATA && !exclude)) throw SysError("Cannot change the exclusion of " + path, errno);
}

bool Excluder::excluded(const std::string& path, const struct stat& st) const {
    if (path == storeRoot_) return true;
    const std::string name = baseName(path);
    for (const auto& pat : patterns_) {
        const bool glob = pat.find_first_of("*?[") != std::string::npos;
        if (pat.find('/') == std::string::npos) {
            if (::fnmatch(pat.c_str(), name.c_str(), 0) == 0) return true;
        } else if (glob ? ::fnmatch(pat.c_str(), path.c_str(), 0) == 0 : path == pat) {
            return true;
        }
    }
    if (standard_) {
        for (const char* p : kStandardPaths)
            if (path == p) return true;
        if (S_ISDIR(st.st_mode)) {
            if (name == ".cache" || name == "lost+found" || name.rfind(".Trash-", 0) == 0) return true;
            if (name == "Trash" && path.size() > 19 && path.compare(path.size() - 19, 19, "/.local/share/Trash") == 0) return true;
            if (isCacheDir(path)) return true;
        }
    }
    return (S_ISDIR(st.st_mode) || S_ISREG(st.st_mode)) && hasExcludeAttribute(path);
}

// ---------------------------------------------------------------- run lock

RunLock::RunLock(const Config& config, const std::string& id)
    : status_(config.runPath(id, ".json")), cancel_(config.runPath(id, ".cancel")),
      fd_(::open(config.runPath(id, ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600)) {
    if (!fd_) throw SysError("Cannot create the lock file", errno);
    // Retry briefly: isRunning() takes the lock for an instant.
    for (int i = 0; ::flock(fd_.get(), LOCK_EX | LOCK_NB) != 0; ++i) {
        if (errno != EWOULDBLOCK) throw SysError("Cannot lock", errno);
        if (i == 10) throw Error("A backup of this profile is already running");
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    ::unlink(cancel_.c_str());
}

RunLock::~RunLock() {
    ::unlink(status_.c_str());
    ::unlink(cancel_.c_str());
}

void RunLock::publish(const Json& s) {
    try {
        writeFileAtomic(status_, s.dump(-1, ' ', false, Json::error_handler_t::replace));
    } catch (const std::exception& e) {
        log::info(std::string("Cannot publish progress: ") + e.what());
    }
}
bool RunLock::cancelRequested() const { return g_stop || ::access(cancel_.c_str(), F_OK) == 0; }

bool RunLock::isRunning(const Config& config, const std::string& id) {
    Fd fd(::open(config.runPath(id, ".lock").c_str(), O_RDONLY | O_CLOEXEC));
    return fd && ::flock(fd.get(), LOCK_SH | LOCK_NB) != 0;
}

Json RunLock::status(const Config& config, const std::string& id) {
    if (!isRunning(config, id)) return nullptr;
    try {
        return Json::parse(readFile(config.runPath(id, ".json")));
    } catch (const std::exception&) {
        return Json(Progress{"scanning", "", 0, 0, 0, 0});
    }
}

bool RunLock::requestCancel(const Config& config, const std::string& id) {
    if (!isRunning(config, id)) return false;
    Fd fd(::open(config.runPath(id, ".cancel").c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600));
    if (!fd) throw SysError("Cannot request cancellation", errno);
    return true;
}

// ---------------------------------------------------------------- backup

namespace {

std::map<std::string, std::string> readXattrs(const std::string& path) {
    std::map<std::string, std::string> out;
    ssize_t len = ::llistxattr(path.c_str(), nullptr, 0);
    if (len <= 0) return out;
    std::string names(static_cast<size_t>(len), '\0');
    len = ::llistxattr(path.c_str(), names.data(), names.size());
    for (ssize_t i = 0; i < len;) {
        const std::string name = names.c_str() + i;
        i += static_cast<ssize_t>(name.size()) + 1;
        std::string value(65536, '\0');
        const ssize_t n = ::lgetxattr(path.c_str(), name.c_str(), value.data(), value.size());
        if (n < 0) continue;
        value.resize(static_cast<size_t>(n));
        out[name] = value;
    }
    return out;
}

void syncDisk(const std::string& path) {
    Fd fd(::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (!fd || ::syncfs(fd.get()) != 0) throw SysError("Cannot flush the backup disk", errno);
}

std::string hashStored(const std::string& path, const ByteCallback& cb) {
    Fd fd(::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
    if (!fd) throw SysError("Cannot open the stored file", errno);
    ::posix_fadvise(fd.get(), 0, 0, POSIX_FADV_DONTNEED); // Read the disk, not our own cache.
    return hashFile(fd.get(), cb);
}

struct Baseline {
    Snapshot snapshot;
    std::unique_ptr<Manifest> manifest;
    bool interrupted;
};

/// Problems with the name on this file system concern one file; anything else concerns the disk.
bool isNameProblem(int err) { return err == ENAMETOOLONG || err == EINVAL || err == EILSEQ; }

class Backup {
public:
    Backup(Config& config, const Profile& p, const BackupOptions& o, const ProgressFn& cb)
        : config_(config), profile_(p), options_(o), callback_(cb), lock_(config, p.id), store_(p), excluder_(p),
          started_(std::time(nullptr)), minFree_(static_cast<std::uint64_t>(config.settings().minFreeSpaceMb) << 20) {}

    Json run() {
        progress_.phase = "scanning";
        report(true);
        for (const auto& s : profile_.sourcePaths) {
            struct stat st{};
            // An unmounted or renamed source must not become an empty backup that ages out the good ones.
            if (::lstat(s.c_str(), &st) != 0) throw SysError("Cannot back up " + s, errno);
            if (S_ISLNK(st.st_mode)) throw Error(s + " is a link; choose the folder it points to instead");
        }
        if (!options_.dryRun) prepareStore();

        for (const auto& s : profile_.sourcePaths) walk(s, true, [this](const std::string& p, const struct stat& st) { count(p, st); });
        problems_ = {}; // The copy pass reports them again.
        if (options_.dryRun)
            return Json{{"dryRun", true}, {"fileCount", progress_.totalFiles}, {"size", progress_.totalBytes}};

        makeRoom(needed_, !codec_.flags());
        snapshot_ = store_.begin(started_);
        manifest_ = std::make_unique<Manifest>(snapshot_.manifestPath(), Manifest::Mode::Create);
        progress_.phase = "copying";
        report(true);
        try {
            for (const auto& s : profile_.sourcePaths) {
                addAncestors(s);
                walk(s, true, [this](const std::string& p, const struct stat& st) { store(p, st); });
            }
        } catch (...) {
            // Keep what is finished, so the next backup continues from here.
            try {
                syncDisk(snapshot_.path);
                manifest_->commit();
            } catch (const std::exception& e) {
                log::info(std::string("Cannot keep the unfinished backup: ") + e.what());
            }
            throw;
        }
        checkpoint();
        if (profile_.verifyAfterBackup) verifyNew();
        return complete();
    }

private:
    void prepareStore() {
        store_.bind(config_);
        diskLock_ = Fd(::open((store_.root() + "/.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600));
        if (!diskLock_) throw SysError("Cannot write to the backup disk", errno);
        if (::flock(diskLock_.get(), LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK)
            throw Error("Another computer or user is writing to this backup");
        store_.removeLeftovers();

        codec_.compressionLevel = profile_.compressionLevel;
        bool newKey = false;
        if (profile_.encryptionEnabled) {
            // Encryption may be switched on later, but a lost key file must not be papered over.
            newKey = !fs::exists(store_.keyInfoPath());
            bool encryptedBefore = false;
            if (newKey)
                for (const auto& s : store_.list()) encryptedBefore |= s.info().value("encrypted", false);
            key_ = unlockKey(store_.keyInfoPath(), config_.passphrase(profile_.id), !encryptedBefore);
            codec_.key = &key_;
        }

        auto partial = store_.interrupted();
        while (partial.size() > 3 && store_.remove(partial.front())) partial.erase(partial.begin());
        recheck_ = fs::exists(store_.recheckFlag());
        if (options_.full) return;
        if (!newKey)
            for (auto it = partial.rbegin(); it != partial.rend(); ++it) addBaseline(*it, Manifest::Mode::Recover);
        const auto done = store_.list();
        if (!done.empty()) addBaseline(done.back(), Manifest::Mode::ReadOnly);
    }

    void addBaseline(const Snapshot& s, Manifest::Mode mode) {
        try {
            baselines_.push_back({s, std::make_unique<Manifest>(s.manifestPath(), mode), mode == Manifest::Mode::Recover});
        } catch (const std::exception& e) {
            log::warn("Not reusing backup " + s.name + ": " + e.what());
        }
    }

    void checkCancel() {
        if (g_stop) throw Cancelled();
        const auto now = Clock::now();
        if (now - lastCancelCheck_ < std::chrono::milliseconds(300)) return;
        lastCancelCheck_ = now;
        if (lock_.cancelRequested()) throw Cancelled();
    }

    void report(bool force = false) {
        const auto now = Clock::now();
        if (!force && now - lastReport_ < std::chrono::milliseconds(500)) return;
        lastReport_ = now;
        if (callback_) callback_(progress_);
        lock_.publish(progress_);
    }

    using Visitor = std::function<void(const std::string&, const struct stat&)>;

    void walk(const std::string& path, bool isRoot, const Visitor& visit) {
        checkCancel();
        struct stat st{};
        if (::lstat(path.c_str(), &st) != 0) {
            if (errno == ENOENT && !isRoot) return; // Deleted since we listed the folder.
            problems_.add("Cannot read " + path + ": " + std::strerror(errno));
            return;
        }
        if (!isRoot && excluder_.excluded(path, st)) return;
        visit(path, st);
        if (!S_ISDIR(st.st_mode)) return;

        std::vector<std::string> names;
        {
            std::unique_ptr<DIR, int (*)(DIR*)> dir(::opendir(path.c_str()), ::closedir);
            if (!dir) {
                problems_.add("Cannot open folder " + path + ": " + std::strerror(errno));
                return;
            }
            errno = 0;
            while (const dirent* d = ::readdir(dir.get())) {
                if (std::strcmp(d->d_name, ".") && std::strcmp(d->d_name, "..")) names.emplace_back(d->d_name);
                errno = 0;
            }
            if (errno) problems_.add("Cannot list folder " + path + ": " + std::strerror(errno));
        }
        std::sort(names.begin(), names.end());
        for (const auto& n : names) walk(joinPath(path, n), false, visit);
    }

    /// First pass: totals for the progress bar and an estimate of the space needed.
    void count(const std::string& path, const struct stat& st) {
        if (!S_ISREG(st.st_mode)) return;
        ++progress_.totalFiles;
        progress_.totalBytes += st.st_size;
        progress_.currentFile = path;
        const bool unchanged = std::any_of(baselines_.begin(), baselines_.end(), [&](const Baseline& b) {
            const auto e = b.manifest->get(path);
            return e && sameContent(*e, st);
        });
        if (!unchanged) needed_ += static_cast<std::uint64_t>(st.st_blocks) * 512 + 4096;
        report();
    }

    bool sameContent(const Entry& e, const struct stat& st) const {
        return e.type == 'f' && e.codec == codec_.flags() && e.size == st.st_size && e.mtimeNs == mtimeNs(st);
    }

    Entry describe(const std::string& path, const struct stat& st) const {
        Entry e;
        e.path = path;
        e.type = S_ISDIR(st.st_mode) ? 'd' : S_ISLNK(st.st_mode) ? 'l' : 'f';
        e.mtimeNs = mtimeNs(st);
        e.ctimeNs = ctimeNs(st);
        e.mode = st.st_mode & 07777;
        e.uid = st.st_uid;
        e.gid = st.st_gid;
        e.xattrs = readXattrs(path);
        return e;
    }

    /// Records the folders above a source so the snapshot can be browsed from "/".
    void addAncestors(const std::string& source) {
        for (std::string p = parentPath(source); !p.empty(); p = parentPath(p)) {
            struct stat st{};
            if (::lstat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) manifest_->add(describe(p, st));
        }
        const std::string parent = parentPath(source);
        if (!parent.empty()) makeDirs(snapshot_.dataPath(parent));
    }

    /// Second pass: store one entry.
    void store(const std::string& path, const struct stat& st) {
        const std::string target = snapshot_.dataPath(path);
        if (S_ISDIR(st.st_mode)) {
            if (::mkdir(target.c_str(), 0700) != 0 && errno != EEXIST) return targetFailed(path, SysError("Cannot store " + path, errno));
            manifest_->add(describe(path, st));
            ++dirs_;
        } else if (S_ISLNK(st.st_mode)) {
            std::string link(PATH_MAX, '\0');
            const ssize_t n = ::readlink(path.c_str(), link.data(), link.size());
            if (n < 0) return problems_.add("Cannot read link " + path + ": " + std::strerror(errno));
            link.resize(static_cast<size_t>(n));
            Entry e = describe(path, st);
            e.target = link;
            // The index is what counts; the link itself only helps when browsing by hand.
            if (::symlink(link.c_str(), target.c_str()) != 0) log::info("Link kept in the index only: " + path);
            manifest_->add(e);
        } else if (S_ISREG(st.st_mode)) {
            progress_.currentFile = path;
            report();
            const std::int64_t before = progress_.bytes;
            for (;;) {
                try {
                    storeFile(path, target);
                    break;
                } catch (const SourceReadError& e) {
                    ::unlink(target.c_str());
                    problems_.add("Cannot read " + path + ": " + std::strerror(e.code));
                    break;
                } catch (const SysError& e) {
                    ::unlink(target.c_str());
                    progress_.bytes = before;
                    if ((e.code == ENOSPC || e.code == EDQUOT) && deleteOldest()) continue;
                    targetFailed(path, e);
                    break;
                }
            }
            ++progress_.files;
            progress_.bytes = before + st.st_size;
            if (++sinceCheckpoint_ >= 5000 || Clock::now() - lastCheckpoint_ > std::chrono::seconds(30)) checkpoint();
        } else {
            ++skipped_; // Sockets, pipes and devices have no contents to back up.
        }
    }

    void targetFailed(const std::string& path, const SysError& e) {
        if (isNameProblem(e.code)) return problems_.add("The backup disk cannot store " + path + ": " + e.what());
        if (e.code == ENOSPC || e.code == EDQUOT) throw Error("The backup disk is full");
        throw e;
    }

    void storeFile(const std::string& path, const std::string& target) {
        Fd src(::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC | O_NOATIME));
        if (!src && errno == EPERM) src = Fd(::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        if (!src) {
            if (errno == ENOENT) return; // Deleted since the scan.
            throw SourceReadError(errno);
        }
        struct stat st{};
        if (::fstat(src.get(), &st) != 0) throw SourceReadError(errno);
        if (!S_ISREG(st.st_mode)) return;
        // Recorded before reading: if the file changes meanwhile, the next backup copies it again.
        Entry e = describe(path, st);
        e.codec = codec_.flags();

        const auto inode = std::make_pair(st.st_dev, st.st_ino);
        if (st.st_nlink > 1) {
            const auto it = hardLinks_.find(inode);
            if (it != hardLinks_.end() && ::link(snapshot_.dataPath(it->second.path).c_str(), target.c_str()) == 0) {
                e.size = it->second.size;
                e.mtimeNs = it->second.mtimeNs;
                e.hash = it->second.hash;
                e.storedSize = it->second.storedSize;
                manifest_->add(e);
                return;
            }
        }
        if (!linkUnchanged(e, src.get(), st, target)) copy(e, src.get(), st, target);
        manifest_->add(e);
        if (st.st_nlink > 1) hardLinks_[inode] = e;
    }

    bool linkUnchanged(Entry& e, int src, const struct stat& st, const std::string& target) {
        for (const auto& b : baselines_) {
            const auto old = b.manifest->get(e.path);
            if (!old || !sameContent(*old, st)) continue;
            const std::string stored = b.snapshot.dataPath(e.path);
            auto onBytes = [&](std::int64_t) { checkCancel(); };
            if (old->ctimeNs != ctimeNs(st)) {
                // Same size and time, but the inode was touched: chmod, or contents replaced with the time preserved.
                if (codec_.flags() != kPlain) continue;
                std::string hash;
                try {
                    hash = hashFile(src, onBytes);
                } catch (const SysError& err) {
                    throw SourceReadError(err.code);
                }
                if (::lseek(src, 0, SEEK_SET) != 0) throw SourceReadError(errno);
                if (hash != old->hash) continue;
            }
            if (recheck_) {
                try {
                    if (hashStored(stored, onBytes) != old->hash) continue;
                } catch (const SysError&) {
                    continue;
                }
            }
            if (::link(stored.c_str(), target.c_str()) != 0) continue; // EMLINK, no hard links, missing: copy instead.
            e.size = old->size;
            e.hash = old->hash;
            e.storedSize = old->storedSize;
            // Still unverified if it came from an interrupted backup.
            e.copied = old->copied && b.interrupted;
            ++linked_;
            return true;
        }
        return false;
    }

    void copy(Entry& e, int src, const struct stat& st, const std::string& target) {
        Fd dst(::open(target.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
        if (!dst) throw SysError("Cannot create " + target, errno);
        const StoredFile stored = encodeFile(src, dst.get(), codec_, [&](std::int64_t n) {
            progress_.bytes += n;
            checkCancel();
            report();
        });
        const struct timespec times[2] = {st.st_mtim, st.st_mtim};
        ::futimens(dst.get(), times);
        e.size = stored.size;
        e.hash = stored.hash;
        e.storedSize = stored.storedSize;
        e.copied = true;
        ++copied_;
        copiedBytes_ += stored.storedSize;
    }

    /// Index rows become durable only after the files they describe.
    void checkpoint() {
        syncDisk(snapshot_.path);
        manifest_->commit();
        sinceCheckpoint_ = 0;
        lastCheckpoint_ = Clock::now();
        makeRoom(0, false);
    }

    void makeRoom(std::uint64_t bytes, bool strict) {
        while (diskSpace(store_.root()).free < bytes + minFree_) {
            if (deleteOldest()) continue;
            const auto free = diskSpace(store_.root()).free;
            if (strict || free < minFree_)
                throw Error("Not enough space on the backup disk: " + std::to_string((bytes + minFree_) >> 20) + " MB needed, " +
                            std::to_string(free >> 20) + " MB available");
            return;
        }
    }

    /// Space-based thinning. Never touches the newest finished snapshot.
    bool deleteOldest() {
        if (!profile_.retention.autoDelete) return false;
        const auto all = store_.list();
        if (all.size() < 2) return false;
        log::info("Making room on the backup disk by deleting the oldest backup");
        if (!store_.remove(all.front())) return false;
        ++thinned_;
        return true;
    }

    void verifyNew() {
        progress_ = {};
        progress_.phase = "verifying";
        manifest_->forStoredFiles(true, [&](const Entry& e) {
            ++progress_.totalFiles;
            progress_.totalBytes += e.storedSize;
        });
        manifest_->forStoredFiles(true, [&](const Entry& e) {
            progress_.currentFile = e.path;
            const std::string hash = hashStored(snapshot_.dataPath(e.path), [&](std::int64_t n) {
                progress_.bytes += n;
                checkCancel();
                report();
            });
            if (hash != e.hash) {
                // Do not keep it as a link source for the next attempt.
                store_.remove(snapshot_);
                writeFileAtomic(store_.recheckFlag(), "");
                throw Error("Verification failed for " + e.path + ": the backup disk may be faulty");
            }
            ++progress_.files;
        });
    }

    Json complete() {
        const std::string status = problems_.count ? "partial" : "success";
        Json info{{"version", 1},
                  {"profileId", profile_.id},
                  {"profileName", profile_.name},
                  {"sourcePaths", profile_.sourcePaths},
                  {"timestamp", formatIso(snapshot_.time)},
                  {"duration", std::time(nullptr) - started_},
                  {"status", status},
                  {"fileCount", manifestFiles()},
                  {"folderCount", dirs_},
                  {"size", totalSize_},
                  {"copiedFiles", copied_},
                  {"copiedSize", copiedBytes_},
                  {"linkedFiles", linked_},
                  {"specialFilesSkipped", skipped_},
                  {"compressed", profile_.compressionLevel > 0},
                  {"encrypted", profile_.encryptionEnabled},
                  {"verified", profile_.verifyAfterBackup},
                  {"errorCount", problems_.count},
                  {"errors", problems_.messages}};
        manifest_.reset();
        writeFileAtomic(snapshot_.path + "/info.json", info.dump(2, ' ', false, Json::error_handler_t::replace) + "\n");
        syncDisk(snapshot_.path);
        store_.finish(snapshot_);
        baselines_.clear();

        // From here on the backup exists; housekeeping must not turn it into a failure.
        try {
            if (recheck_) fs::remove(store_.recheckFlag());
            for (const auto& s : store_.interrupted()) store_.remove(s);
            if (profile_.retention.autoDelete) thinned_ += static_cast<int>(prune(store_, profile_.retention, false).size());
        } catch (const std::exception& e) {
            log::warn(std::string("Clean-up after the backup failed: ") + e.what());
        }
        info["id"] = backupId(profile_.id, snapshot_.name);
        info["deletedBackups"] = thinned_;
        return info;
    }

    std::int64_t manifestFiles() {
        std::int64_t n = 0;
        manifest_->forStoredFiles(false, [&](const Entry& e) {
            ++n;
            totalSize_ += e.size;
        });
        return n;
    }

    Config& config_;
    const Profile& profile_;
    BackupOptions options_;
    ProgressFn callback_;
    RunLock lock_;
    Store store_;
    Excluder excluder_;
    std::time_t started_;
    std::uint64_t minFree_;
    Fd diskLock_;
    MasterKey key_{};
    CodecOptions codec_;
    std::vector<Baseline> baselines_;
    bool recheck_ = false;
    Snapshot snapshot_;
    std::unique_ptr<Manifest> manifest_;
    std::map<std::pair<dev_t, ino_t>, Entry> hardLinks_;
    Progress progress_;
    Problems problems_;
    std::uint64_t needed_ = 0;
    std::int64_t dirs_ = 0, skipped_ = 0, copied_ = 0, copiedBytes_ = 0, linked_ = 0, totalSize_ = 0;
    int thinned_ = 0;
    int sinceCheckpoint_ = 0;
    Clock::time_point lastCheckpoint_ = Clock::now(), lastReport_{}, lastCancelCheck_{};
};

} // namespace

Json runBackup(Config& config, const Profile& profile, const BackupOptions& options, const ProgressFn& onProgress) {
    if (options.dryRun) return Backup(config, profile, options, onProgress).run();

    log::info("Backup of '" + profile.name + "' started");
    auto finish = [&](std::time_t started, bool ok, const std::string& error) {
        ProfileState s = config.state(profile.id);
        s.lastAttempt = started;
        if (ok) s.lastSuccess = started;
        s.lastError = error;
        config.saveState(profile.id, s);
    };
    const std::time_t started = std::time(nullptr);
    try {
        Json info = Backup(config, profile, options, onProgress).run();
        finish(started, true, "");
        log::info("Backup " + info["id"].get<std::string>() + " finished: " + std::to_string(info["copiedFiles"].get<long>()) +
                  " files copied, " + std::to_string(info["errorCount"].get<long>()) + " problems");
        return info;
    } catch (const Cancelled&) {
        finish(started, false, "");
        log::info("Backup of '" + profile.name + "' was stopped");
        throw;
    } catch (const std::exception& e) {
        finish(started, false, e.what());
        throw;
    }
}

Json verifySnapshot(const Store& store, const Snapshot& snapshot, const ProgressFn& onProgress) {
    ReadGuard guard(store);
    Manifest manifest(snapshot.manifestPath(), Manifest::Mode::ReadOnly);
    Progress p;
    p.phase = "verifying";
    manifest.forStoredFiles(false, [&](const Entry& e) {
        ++p.totalFiles;
        p.totalBytes += e.storedSize;
    });
    std::vector<std::string> damaged;
    auto last = Clock::time_point{};
    manifest.forStoredFiles(false, [&](const Entry& e) {
        p.currentFile = e.path;
        bool ok = false;
        try {
            ok = hashStored(snapshot.dataPath(e.path), [&](std::int64_t n) {
                     p.bytes += n;
                     if (g_stop) throw Cancelled();
                 }) == e.hash;
        } catch (const SysError& err) {
            log::warn(e.path + ": " + err.what());
        }
        if (!ok) damaged.push_back(e.path);
        ++p.files;
        if (onProgress && Clock::now() - last > std::chrono::milliseconds(500)) {
            last = Clock::now();
            onProgress(p);
        }
    });
    if (!damaged.empty()) writeFileAtomic(store.recheckFlag(), "");
    return Json{{"files", p.files}, {"bytes", p.bytes}, {"damaged", damaged}};
}

std::vector<std::string> prune(Store& store, const Retention& retention, bool dryRun) {
    std::vector<std::time_t> times;
    const auto all = store.list();
    for (const auto& s : all) times.push_back(s.time);
    std::vector<std::string> out;
    for (std::time_t t : expired(times, retention)) {
        for (const auto& s : all) {
            if (s.time != t) continue;
            if (!dryRun && !store.remove(s)) return out; // A restore is reading; next time.
            out.push_back(s.name);
        }
    }
    return out;
}

} // namespace utm
