#include "utm/store.hpp"
#include "utm/logging.hpp"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <set>
#include <sys/file.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace utm {
namespace {
constexpr const char* kFolder = "/ubuntu-time-machine";

std::string markerId(const std::string& destination) {
    const std::string file = destination + kFolder + "/destination.json";
    if (!fs::exists(file)) return "";
    return Json::parse(readFile(file)).value("id", "");
}

void syncDir(const std::string& path) {
    Fd fd(::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (fd) ::fsync(fd.get()); // Not supported everywhere; the data itself is already synced.
}
} // namespace

Json Snapshot::info() const { return Json::parse(readFile(path + "/info.json")); }

DiskSpace diskSpace(const std::string& path) {
    struct statvfs v{};
    if (::statvfs(path.c_str(), &v) != 0) throw SysError("Cannot read free space of " + path, errno);
    return {static_cast<std::uint64_t>(v.f_blocks) * v.f_frsize, static_cast<std::uint64_t>(v.f_bavail) * v.f_frsize};
}

Store::Store(const Profile& p) : destination_(p.destinationPath), id_(p.id) {
    if (!isValidId(id_)) throw Error("Invalid profile id: " + id_);
    root_ = destination_ + kFolder + "/" + id_;
}

bool Store::connected(const Profile& p, const ProfileState& s, std::string* reason) {
    std::string why;
    struct stat st{}, slash{};
    if (::stat(p.destinationPath.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        why = "The backup disk is not connected (" + p.destinationPath + " does not exist)";
    } else {
        std::string id;
        try {
            id = markerId(p.destinationPath);
        } catch (const std::exception& e) {
            why = std::string("The backup disk cannot be read: ") + e.what();
        }
        if (why.empty() && !s.destinationId.empty() && id != s.destinationId) {
            // An unmounted disk leaves an empty folder behind. Writing there would fill the system disk.
            why = id.empty() ? "The backup disk is not connected (" + p.destinationPath + " holds no backups)"
                             : "A different backup disk is connected at " + p.destinationPath;
        } else if (why.empty() && id.empty() && ::stat("/", &slash) == 0 && st.st_dev == slash.st_dev &&
                   (isWithin(p.destinationPath, "/media") || isWithin(p.destinationPath, "/run/media"))) {
            why = "No disk is mounted at " + p.destinationPath;
        }
    }
    if (reason) *reason = why;
    return why.empty();
}

void Store::bind(Config& config) {
    ProfileState s = config.state(id_);
    Profile p;
    p.destinationPath = destination_;
    std::string why;
    if (!connected(p, s, &why)) throw Error(why);
    makeDirs(destination_ + kFolder, 0755);
    std::string id = markerId(destination_);
    if (id.empty()) {
        id = randomHex(16);
        writeFileAtomic(destination_ + kFolder + "/destination.json", Json{{"id", id}}.dump() + "\n", 0644);
    }
    if (s.destinationId != id) {
        s.destinationId = id;
        config.saveState(id_, s);
    }
    makeDirs(root_, 0700);
}

std::vector<Snapshot> Store::scan(const std::string& suffix) const {
    std::vector<Snapshot> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(root_, ec)) {
        std::string file = e.path().filename().string();
        if (file.size() != 16 + suffix.size() || file.compare(16, std::string::npos, suffix) != 0) continue;
        Snapshot s;
        s.name = file.substr(0, 16);
        s.time = parseSnapshotName(s.name);
        s.path = e.path().string();
        if (s.time >= 0 && !e.is_symlink() && e.is_directory()) out.push_back(s);
    }
    std::sort(out.begin(), out.end(), [](const Snapshot& a, const Snapshot& b) { return a.time < b.time; });
    return out;
}

std::vector<Snapshot> Store::list() const { return scan(""); }
std::vector<Snapshot> Store::interrupted() const { return scan(".inprogress"); }

Snapshot Store::require(const std::string& name) const {
    for (auto& s : list())
        if (s.name == name || (name == "latest" && s.name == list().back().name)) return s;
    throw Error("Backup not found: " + name);
}

Snapshot Store::begin(std::time_t now) {
    // Names must keep increasing even if the clock went backwards.
    for (const auto& v : {list(), interrupted()})
        if (!v.empty()) now = std::max(now, v.back().time + 1);
    Snapshot s;
    s.name = formatSnapshotName(now);
    s.time = now;
    s.path = root_ + "/" + s.name + ".inprogress";
    makeDirs(s.path + "/data");
    return s;
}

void Store::finish(Snapshot& s) {
    const std::string final = root_ + "/" + s.name;
    if (::rename(s.path.c_str(), final.c_str()) != 0) throw SysError("Cannot finish the backup", errno);
    s.path = final;
    syncDir(root_);
    updateLatest();
}

void Store::updateLatest() const {
    const auto all = list();
    const std::string link = root_ + "/latest", tmp = link + ".tmp";
    ::unlink(tmp.c_str());
    if (all.empty()) {
        ::unlink(link.c_str());
    } else if (::symlink(all.back().name.c_str(), tmp.c_str()) == 0) { // FAT has no symlinks; it is only a convenience
        ::rename(tmp.c_str(), link.c_str());
    }
}

bool Store::remove(const Snapshot& s) {
    Fd lock(::open((root_ + "/.readers").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600));
    if (!lock) throw SysError("Cannot lock " + root_, errno);
    if (::flock(lock.get(), LOCK_EX | LOCK_NB) != 0) return false;
    // Rename first: if deletion is interrupted, half a snapshot must not look like a whole one.
    const std::string trash = root_ + "/" + s.name + ".deleting";
    if (::rename(s.path.c_str(), trash.c_str()) != 0) throw SysError("Cannot delete backup " + s.name, errno);
    syncDir(root_);
    updateLatest();
    fs::remove_all(trash);
    log::info("Deleted backup " + backupId(id_, s.name));
    return true;
}

void Store::removeLeftovers() {
    for (const auto& s : scan(".deleting")) fs::remove_all(s.path);
}

ReadGuard::ReadGuard(const Store& store)
    : fd_(::open((store.root() + "/.readers").c_str(), O_RDONLY | O_CREAT | O_CLOEXEC, 0600)) {
    // On a read-only disk nothing can be deleted either, so no lock is needed.
    if (fd_) ::flock(fd_.get(), LOCK_SH);
}

std::vector<std::time_t> expired(std::vector<std::time_t> times, const Retention& r) {
    std::sort(times.rbegin(), times.rend());
    if (times.empty()) return {};
    std::set<std::time_t> keep{times.front()};
    auto keepPer = [&](const char* format, int count) {
        std::string last;
        for (std::time_t t : times) {
            if (count <= 0) break;
            std::tm tm{};
            localtime_r(&t, &tm);
            char period[32];
            std::strftime(period, sizeof period, format, &tm);
            if (last == period) continue;
            last = period;
            keep.insert(t);
            --count;
        }
    };
    // Recent backups are all kept, so backing up twice in an hour never discards a version.
    for (std::time_t t : times)
        if (times.front() - t < static_cast<std::time_t>(r.keepHourly) * 3600) keep.insert(t);
    keepPer("%Y%m%d", r.keepDaily);
    keepPer("%G%V", r.keepWeekly);
    keepPer("%Y%m", r.keepMonthly);
    keepPer("%Y", r.keepYearly);

    std::vector<std::time_t> out;
    for (auto it = times.rbegin(); it != times.rend(); ++it)
        if (!keep.count(*it)) out.push_back(*it);
    return out;
}

std::string backupId(const std::string& profile, const std::string& snapshot) { return profile + "@" + snapshot; }

std::pair<std::string, std::string> parseBackupId(const std::string& id) {
    auto at = id.find('@');
    if (at == std::string::npos) throw Error("A backup id looks like PROFILE@20250101-120000Z (or PROFILE@latest)");
    return {id.substr(0, at), id.substr(at + 1)};
}

} // namespace utm
