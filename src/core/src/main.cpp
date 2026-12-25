/**
 * @file main.cpp
 * @brief Command line of the backup engine. The graphical app uses the same commands with --json.
 *
 * Exit status: 0 success, 1 failure, 2 wrong usage, 3 finished but some files had problems,
 * 130 stopped.
 */
#include "utm/backup_engine.hpp"
#include "utm/codec.hpp"
#include "utm/logging.hpp"
#include "utm/manifest.hpp"
#include "utm/restore_engine.hpp"
#include "utm/scheduler.hpp"
#include "utm/system_utils.hpp"

#include <csignal>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <termios.h>
#include <unistd.h>

using namespace utm;

namespace {

struct UsageError : Error {
    using Error::Error;
};

constexpr const char* kHelp = R"(Ubuntu Time Machine )" UTM_VERSION R"(

Usage: ubuntu-time-machine COMMAND [options]

Backing up
  backup-now                          Back up every profile
  start-backup  -p PROFILE [--full] [--dry-run]
  stop                                Stop all running backups
  cancel-backup -p PROFILE            Stop one
  status                              Disks, last backups and what is running

Finding and restoring
  list-backups   -p PROFILE
  backup-details -b BACKUP
  browse-backup  -b BACKUP [--path /home/me]
  file-history   -p PROFILE --path FILE     The different versions of a file
  start-restore  -b BACKUP --path FILE [--path ...] [--target-path DIR]
                 [--conflict rename|skip|overwrite]     (default: rename, keeps both)

Looking after backups
  verify         -b BACKUP            Compare stored files with their checksums
  prune          -p PROFILE [--dry-run]
  delete-backup  -b BACKUP

Profiles
  list-profiles
  save-profile   --profile-data JSON  ('-' reads standard input)
  delete-profile -p PROFILE           Existing backups stay on the disk
  set-passphrase -p PROFILE           Reads the passphrase from standard input
  reset-destination -p PROFILE        Accept a new disk at the same location
  exclude PATH... | include PATH... | is-excluded PATH...

Other
  get-settings | save-settings --settings-data JSON
  system-info
  daemon                              Run scheduled backups until stopped
  service enable|disable|status       The background service of the current user

A BACKUP is PROFILE@20250131-100000Z or PROFILE@latest.
Options: --json (machine readable), --config DIR, --verbose, --help, --version
)";

const std::set<std::string> kFlags = {"--json", "--verbose", "--full", "--dry-run"};
const std::set<std::string> kValues = {"--config", "--profile-id", "--backup-id", "--path", "--target-path",
                                       "--conflict", "--profile-data", "--settings-data", "--interval"};
const std::map<std::string, std::string> kShort = {{"-p", "--profile-id"}, {"--profile", "--profile-id"}, {"-b", "--backup-id"}};
// Version 2.0 spelled some commands as options.
const std::map<std::string, std::string> kAliases = {
    {"backup", "start-backup"}, {"restore", "start-restore"}, {"history", "list-backups"},
    {"--daemon", "daemon"},     {"-d", "daemon"},             {"--list-profiles", "list-profiles"}};

struct Args {
    std::string command;
    std::set<std::string> flags;
    std::map<std::string, std::vector<std::string>> values;
    std::vector<std::string> positional;

    bool flag(const std::string& f) const { return flags.count(f) > 0; }
    std::string get(const std::string& k, const std::string& def = "") const {
        auto it = values.find(k);
        return it == values.end() ? def : it->second.back();
    }
    std::string need(const std::string& k) const {
        if (!values.count(k)) throw UsageError(command + " needs " + k);
        return get(k);
    }
    std::vector<std::string> all(const std::string& k) const {
        auto it = values.find(k);
        return it == values.end() ? std::vector<std::string>{} : it->second;
    }
};

Args parse(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        std::string s = argv[i];
        if (a.command.empty() && kAliases.count(s)) {
            a.command = kAliases.at(s);
            continue;
        }
        std::string value;
        bool hasValue = false;
        if (s.rfind("--", 0) == 0) {
            if (auto eq = s.find('='); eq != std::string::npos) {
                value = s.substr(eq + 1);
                s.resize(eq);
                hasValue = true;
            }
        }
        if (kShort.count(s)) s = kShort.at(s);
        if (s == "--help" || s == "-h" || s == "help") a.command = "help";
        else if (s == "--version" || s == "-v") a.command = "version";
        else if (kFlags.count(s) && !hasValue) a.flags.insert(s);
        else if (kValues.count(s)) {
            if (!hasValue) {
                if (++i >= argc) throw UsageError(s + " needs a value");
                value = argv[i];
            }
            a.values[s].push_back(value);
        } else if (s.size() > 1 && s[0] == '-') throw UsageError("Unknown option " + s);
        else if (a.command.empty()) a.command = s;
        else a.positional.push_back(s);
    }
    return a;
}

std::string dumpJson(const Json& j) { return j.dump(-1, ' ', false, Json::error_handler_t::replace); }

std::string localTime(std::time_t t) {
    if (!t) return "never";
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
    return buf;
}

std::string humanSize(double n) {
    const char* units[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    int i = 0;
    while (n >= 1000 && i < 5) {
        n /= 1000;
        ++i;
    }
    std::ostringstream o;
    o << std::fixed << std::setprecision(i ? 1 : 0) << n << " " << units[i];
    return o.str();
}

std::string readStdin(bool secret) {
    termios old{};
    const bool tty = secret && ::isatty(0) && ::tcgetattr(0, &old) == 0;
    if (tty) {
        std::cerr << "Passphrase: " << std::flush;
        termios quiet = old;
        quiet.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        ::tcsetattr(0, TCSAFLUSH, &quiet);
    }
    std::string s;
    if (secret) std::getline(std::cin, s);
    else s.assign(std::istreambuf_iterator<char>(std::cin), {});
    if (tty) {
        ::tcsetattr(0, TCSAFLUSH, &old);
        std::cerr << std::endl;
    }
    return s;
}

class App {
public:
    explicit App(const Args& a)
        : args_(a), json_(a.flag("--json")),
          config_(std::filesystem::absolute(a.get("--config", Config::defaultDirectory())).lexically_normal().string()) {
        log::init(config_.directory() + "/logs", a.flag("--verbose"));
    }

    int run() {
        const std::string& c = args_.command;
        if (c == "list-profiles") return listProfiles();
        if (c == "save-profile") return saveProfile();
        if (c == "delete-profile") return deleteProfile();
        if (c == "set-passphrase") return setPassphrase();
        if (c == "reset-destination") return resetDestination();
        if (c == "get-settings") return print(Json(config_.settings()));
        if (c == "save-settings") return saveSettings();
        if (c == "start-backup") return backup(profile());
        if (c == "backup-now") return backupNow();
        if (c == "cancel-backup") return cancel({profile()});
        if (c == "stop") return cancel(config_.profiles());
        if (c == "status") return status();
        if (c == "list-backups") return listBackups();
        if (c == "backup-details") return details();
        if (c == "browse-backup") return browse();
        if (c == "file-history") return fileHistory();
        if (c == "start-restore") return startRestore();
        if (c == "verify") return verify();
        if (c == "prune") return pruneBackups();
        if (c == "delete-backup") return deleteBackup();
        if (c == "exclude" || c == "include" || c == "is-excluded") return exclusion();
        if (c == "system-info") return print(system::info());
        if (c == "daemon") return daemon();
        if (c == "service") return service();
        throw UsageError("Unknown command: " + c);
    }

private:
    Profile profile() const { return config_.requireProfile(args_.need("--profile-id")); }

    struct Selected {
        Profile profile;
        Store store;
        Snapshot snapshot;
    };
    Selected selected() const {
        const auto [pid, name] = parseBackupId(args_.need("--backup-id"));
        Profile p = config_.requireProfile(pid);
        std::string why;
        if (!Store::connected(p, config_.state(p.id), &why)) throw Error(why);
        Store s(p);
        Snapshot snap = s.require(name);
        return {p, s, snap};
    }

    int print(const Json& j) const {
        std::cout << (json_ ? dumpJson(j) : j.dump(2, ' ', false, Json::error_handler_t::replace)) << std::endl;
        return 0;
    }
    int done(const Json& j, const std::string& text) const {
        std::cout << (json_ ? dumpJson(j) : text) << std::endl;
        return 0;
    }

    ProgressFn progress() const {
        if (json_) return [](const Progress& p) { std::cout << "PROGRESS:" << dumpJson(p) << std::endl; };
        if (!::isatty(1)) return nullptr;
        return [](const Progress& p) {
            std::cout << "\r\033[K" << p.phase << ": " << p.files << " / " << p.totalFiles << " files, " << humanSize(static_cast<double>(p.bytes))
                      << " / " << humanSize(static_cast<double>(p.totalBytes)) << std::flush;
        };
    }
    void endProgress() const {
        if (!json_ && ::isatty(1)) std::cout << "\r\033[K" << std::flush;
    }

    int listProfiles() {
        Json out = Json::array();
        for (const auto& p : config_.profiles()) {
            Json j = p;
            j["hasPassphrase"] = !config_.passphrase(p.id).empty();
            out.push_back(j);
            if (!json_) std::cout << p.id << "\t" << p.name << "\t-> " << p.destinationPath << "\n";
        }
        if (json_) return print(Json{{"profiles", out}});
        if (out.empty()) std::cout << "No profiles yet.\n";
        return 0;
    }

    int saveProfile() {
        std::string data = args_.need("--profile-data");
        if (data == "-") data = readStdin(false);
        Profile p = profileFromJson(Json::parse(data));
        const auto old = p.id.empty() ? std::nullopt : config_.findProfile(p.id);
        if (old && RunLock::isRunning(config_, p.id)) throw Error("Stop the running backup before changing this profile");
        for (const auto& s : p.sourcePaths)
            if (!std::filesystem::exists(s)) throw Error("Folder does not exist: " + s);
        if ((!old || old->destinationPath != p.destinationPath) && !std::filesystem::is_directory(p.destinationPath))
            throw Error("The backup destination does not exist: " + p.destinationPath);
        p = config_.saveProfile(p);
        return done(Json{{"profile", p}}, "Saved profile " + p.id);
    }

    int deleteProfile() {
        const Profile p = profile();
        if (RunLock::isRunning(config_, p.id)) throw Error("Stop the running backup before deleting this profile");
        config_.deleteProfile(p.id);
        return done(Json{{"deleted", p.id}}, "Deleted profile " + p.name + ". Its backups are still in " + Store(p).root());
    }

    int setPassphrase() {
        const Profile p = profile();
        const std::string pass = readStdin(true);
        Store store(p);
        // Existing backups cannot be re-encrypted, so refuse a passphrase that would not open them.
        if (std::filesystem::exists(store.keyInfoPath())) unlockKey(store.keyInfoPath(), pass, false);
        config_.setPassphrase(p.id, pass);
        return done(Json{{"ok", true}}, "Passphrase saved. Keep a copy: without it the backups cannot be read.");
    }

    int resetDestination() {
        const Profile p = profile();
        ProfileState s = config_.state(p.id);
        s.destinationId.clear();
        s.lastSuccess = 0;
        config_.saveState(p.id, s);
        return done(Json{{"ok", true}}, "The next backup will use whatever disk is at " + p.destinationPath);
    }

    int saveSettings() {
        std::string data = args_.need("--settings-data");
        if (data == "-") data = readStdin(false);
        const Settings s = settingsFromJson(Json::parse(data), config_.settings());
        config_.saveSettings(s);
        return print(Json(s));
    }

    int backup(const Profile& p) {
        const Json r = runBackup(config_, p, {args_.flag("--full"), args_.flag("--dry-run")}, progress());
        endProgress();
        if (json_) print(r);
        else if (r.value("dryRun", false))
            std::cout << r["fileCount"] << " files, " << humanSize(r["size"].get<double>()) << " would be backed up\n";
        else
            std::cout << "Backup " << r["id"].get<std::string>() << " finished: " << r["fileCount"] << " files, " << r["copiedFiles"]
                      << " new or changed (" << humanSize(r["copiedSize"].get<double>()) << ")\n";
        const bool partial = r.value("status", "") == "partial";
        if (partial && !json_) std::cout << r["errorCount"] << " items could not be read, see backup-details\n";
        return partial ? 3 : 0;
    }

    int backupNow() {
        const auto all = config_.profiles();
        if (all.empty()) throw Error("There are no profiles to back up");
        const bool notify = config_.settings().showNotifications && !::isatty(1) && !json_;
        int rc = 0;
        for (const auto& p : all) {
            try {
                const int r = backup(p);
                if (rc == 0) rc = r;
                if (notify) system::notify(r ? "Backup finished with problems" : "Backup finished", p.name, r != 0);
            } catch (const Cancelled&) {
                throw;
            } catch (const std::exception& e) {
                std::cerr << p.name << ": " << e.what() << std::endl;
                if (notify) system::notify("Backup failed", "'" + p.name + "': " + e.what(), true);
                rc = 1;
            }
        }
        return rc;
    }

    int cancel(const std::vector<Profile>& profiles) {
        Json stopped = Json::array();
        for (const auto& p : profiles)
            if (RunLock::requestCancel(config_, p.id)) stopped.push_back(p.id);
        if (stopped.empty() && args_.command == "cancel-backup") throw Error("No backup is running");
        return done(Json{{"stopped", stopped}}, stopped.empty() ? "No backup is running" : "Stopping. The next backup continues from here.");
    }

    int status() {
        Json out = Json::array();
        for (const auto& p : config_.profiles()) {
            const ProfileState s = config_.state(p.id);
            std::string why;
            const bool connected = Store::connected(p, s, &why);
            const Json running = RunLock::status(config_, p.id);
            Json j{{"id", p.id}, {"name", p.name}, {"connected", connected}, {"message", why}, {"running", !running.is_null()},
                   {"progress", running}, {"lastSuccess", s.lastSuccess}, {"lastAttempt", s.lastAttempt}, {"lastError", s.lastError},
                   {"nextRun", nextRun(p.schedule, s, std::time(nullptr))}, {"scheduleEnabled", p.schedule.enabled},
                   {"backupCount", 0}, {"latest", nullptr}, {"destinationPath", p.destinationPath}};
            if (connected) {
                const DiskSpace d = diskSpace(p.destinationPath);
                j["totalSpace"] = d.total;
                j["freeSpace"] = d.free;
                const auto all = Store(p).list();
                j["backupCount"] = all.size();
                if (!all.empty()) {
                    j["latest"] = summary(p, all.back());
                    j["oldest"] = all.front().time;
                }
            }
            out.push_back(j);
            if (json_) continue;
            std::cout << p.name << " (" << p.id << ")\n"
                      << "  Last backup: " << localTime(s.lastSuccess) << "\n";
            if (p.schedule.enabled) std::cout << "  Next backup: " << localTime(j["nextRun"].get<std::time_t>()) << "\n";
            else std::cout << "  Automatic backups are off\n";
            if (connected) std::cout << "  Disk:        " << humanSize(j["freeSpace"].get<double>()) << " free of " << humanSize(j["totalSpace"].get<double>())
                                     << ", " << j["backupCount"] << " backups\n";
            else std::cout << "  Disk:        " << why << "\n";
            if (!running.is_null()) std::cout << "  Running:     " << running.value("phase", "") << ", " << static_cast<int>(running.value("percentComplete", 0.0)) << " %\n";
            if (!s.lastError.empty()) std::cout << "  Last error:  " << s.lastError << "\n";
        }
        if (json_) return print(Json{{"profiles", out}});
        if (out.empty()) std::cout << "No profiles yet.\n";
        return 0;
    }

    static Json summary(const Profile& p, const Snapshot& s) {
        Json j{{"id", backupId(p.id, s.name)}, {"profileId", p.id}, {"time", s.time}};
        try {
            const Json i = s.info();
            for (const char* k : {"fileCount", "size", "copiedFiles", "copiedSize", "status", "errorCount", "duration", "encrypted", "compressed"})
                if (i.contains(k)) j[k] = i[k];
        } catch (const std::exception&) {
            j["status"] = "damaged";
        }
        return j;
    }

    int listBackups() {
        const Profile p = profile();
        std::string why;
        if (!Store::connected(p, config_.state(p.id), &why)) throw Error(why);
        Json out = Json::array();
        for (const auto& s : Store(p).list()) out.push_back(summary(p, s));
        if (json_) return print(Json{{"backups", out}});
        if (out.empty()) std::cout << "No backups yet.\n";
        for (const auto& b : out)
            std::cout << b["id"].get<std::string>() << "  " << localTime(b["time"].get<std::time_t>()) << "  " << b.value("fileCount", 0L) << " files, "
                      << humanSize(b.value("size", 0.0)) << ", " << humanSize(b.value("copiedSize", 0.0)) << " new, " << b.value("status", "") << "\n";
        return 0;
    }

    int details() {
        const Selected s = selected();
        Json j = s.snapshot.info();
        j["id"] = backupId(s.profile.id, s.snapshot.name);
        j["path"] = s.snapshot.path;
        return print(j);
    }

    static Json entryJson(const Entry& e) {
        return Json{{"name", baseName(e.path)}, {"path", e.path}, {"type", e.type == 'd' ? "directory" : e.type == 'l' ? "link" : "file"},
                    {"size", e.size}, {"mtime", e.mtimeNs / 1000000000}, {"mode", e.mode}, {"target", e.target}};
    }

    int browse() {
        const Selected s = selected();
        const std::string path = normalizePath(args_.get("--path", "/"));
        Manifest m(s.snapshot.manifestPath(), Manifest::Mode::ReadOnly);
        const auto dir = m.get(path);
        // The app keeps the folder while moving through time, so absence is an answer rather than an error.
        const bool found = dir && dir->type == 'd';
        Json items = Json::array();
        if (found) for (const auto& e : m.children(path)) items.push_back(entryJson(e));
        if (json_) return print(Json{{"path", path}, {"exists", found}, {"items", items}});
        if (!found) throw Error("No such folder in this backup: " + path);
        for (const auto& i : items)
            std::cout << localTime(i["mtime"].get<std::time_t>()) << "  " << std::setw(10) << (i["type"] == "file" ? humanSize(i["size"].get<double>()) : i["type"].get<std::string>())
                      << "  " << i["name"].get<std::string>() << "\n";
        return 0;
    }

    int fileHistory() {
        const Profile p = profile();
        const std::string path = normalizePath(args_.need("--path"));
        std::string why;
        if (!Store::connected(p, config_.state(p.id), &why)) throw Error(why);
        Json out = Json::array();
        std::int64_t size = -1, mtime = 0;
        for (const auto& s : Store(p).list()) {
            const auto e = Manifest(s.manifestPath(), Manifest::Mode::ReadOnly).get(path);
            if (!e || e->type != 'f' || (e->size == size && e->mtimeNs == mtime)) continue;
            size = e->size;
            mtime = e->mtimeNs;
            Json j = entryJson(*e);
            j["backupId"] = backupId(p.id, s.name);
            j["backupTime"] = s.time;
            out.push_back(j);
        }
        if (json_) return print(Json{{"versions", out}});
        if (out.empty()) throw Error("Not in any backup: " + path);
        for (const auto& v : out)
            std::cout << v["backupId"].get<std::string>() << "  modified " << localTime(v["mtime"].get<std::time_t>()) << "  " << humanSize(v["size"].get<double>()) << "\n";
        return 0;
    }

    int startRestore() {
        const Selected s = selected();
        RestoreRequest r;
        r.paths = args_.all("--path");
        r.targetPath = args_.get("--target-path");
        const std::string c = args_.get("--conflict", "rename");
        if (c == "skip") r.conflict = Conflict::Skip;
        else if (c == "overwrite") r.conflict = Conflict::Overwrite;
        else if (c != "rename") throw UsageError("--conflict must be rename, skip or overwrite");
        MasterKey key{};
        const bool encrypted = s.snapshot.info().value("encrypted", false);
        if (encrypted) key = unlockKey(s.store.keyInfoPath(), config_.passphrase(s.profile.id), false);
        const Json j = restore(s.store, s.snapshot, r, encrypted ? &key : nullptr, progress());
        endProgress();
        done(j, "Restored " + dumpJson(j["restoredFiles"]) + " files, skipped " + dumpJson(j["skippedFiles"]) + ", problems " + dumpJson(j["errorCount"]));
        return j["errorCount"] == 0 ? 0 : 3;
    }

    int verify() {
        const Selected s = selected();
        const Json j = verifySnapshot(s.store, s.snapshot, progress());
        endProgress();
        const size_t bad = j["damaged"].size();
        std::string text = dumpJson(j["files"]) + " files checked, " + std::to_string(bad) + " damaged";
        for (const auto& d : j["damaged"]) text += "\n  " + d.get<std::string>();
        if (bad) text += "\nThe next backup will replace damaged files that still exist on this computer.";
        done(j, text);
        return bad ? 1 : 0;
    }

    int pruneBackups() {
        const Profile p = profile();
        std::string why;
        if (!Store::connected(p, config_.state(p.id), &why)) throw Error(why);
        RunLock lock(config_, p.id);
        Store store(p);
        const bool dry = args_.flag("--dry-run");
        const auto names = prune(store, p.retention, dry);
        std::string text = std::string(dry ? "Would delete " : "Deleted ") + std::to_string(names.size()) + " backups";
        for (const auto& n : names) text += "\n  " + n;
        return done(Json{{"deleted", names}}, text);
    }

    int deleteBackup() {
        Selected s = selected();
        RunLock lock(config_, s.profile.id);
        if (!s.store.remove(s.snapshot)) throw Error("Files are being restored from this profile; try again later");
        return done(Json{{"deleted", s.snapshot.name}}, "Deleted backup " + s.snapshot.name);
    }

    int exclusion() {
        if (args_.positional.empty()) throw UsageError(args_.command + " needs a path");
        Json out = Json::array();
        for (const auto& raw : args_.positional) {
            const std::string p = std::filesystem::absolute(raw).lexically_normal().string();
            if (!std::filesystem::exists(std::filesystem::symlink_status(p))) throw Error("Does not exist: " + p);
            if (args_.command != "is-excluded") Excluder::setExcludeAttribute(p, args_.command == "exclude");
            const bool ex = Excluder::hasExcludeAttribute(p);
            out.push_back({{"path", p}, {"excluded", ex}});
            if (!json_) std::cout << (ex ? "[Excluded] " : "[Included] ") << p << "\n";
        }
        return json_ ? print(Json{{"items", out}}) : 0;
    }

    int daemon() {
        int tick = 60;
        try {
            tick = std::stoi(args_.get("--interval", "60"));
        } catch (const std::exception&) {
            tick = 0;
        }
        if (tick < 1) throw UsageError("--interval must be a number of seconds");
        runDaemon(config_, tick);
        return 0;
    }

    int service() {
        const std::string what = args_.positional.empty() ? "status" : args_.positional[0];
        const std::string unit = "ubuntu-time-machine.service";
        if (what == "enable" || what == "disable") {
            const int rc = system::run({"systemctl", "--user", what, "--now", unit});
            if (rc != 0) throw Error("systemctl could not " + what + " the backup service");
        } else if (what != "status") {
            throw UsageError("service needs enable, disable or status");
        }
        const bool active = system::run({"systemctl", "--user", "is-active", "--quiet", unit}) == 0;
        const bool enabled = system::run({"systemctl", "--user", "is-enabled", "--quiet", unit}) == 0;
        return done(Json{{"active", active}, {"enabled", enabled}},
                    std::string("The backup service is ") + (active ? "running" : "not running") + (enabled ? " and starts at login" : ""));
    }

    const Args& args_;
    bool json_;
    Config config_;
};

} // namespace

int main(int argc, char** argv) {
    struct sigaction sa{};
    sa.sa_handler = [](int) { g_stop = true; };
    ::sigaction(SIGINT, &sa, nullptr);
    ::sigaction(SIGTERM, &sa, nullptr);
    ::signal(SIGPIPE, SIG_IGN);
    ::umask(077);

    bool json = false;
    auto fail = [&](const std::string& message, int code) {
        if (json) std::cout << dumpJson(Json{{"error", message}}) << std::endl;
        else std::cerr << "ubuntu-time-machine: " << message << std::endl;
        return code;
    };
    try {
        const Args args = parse(argc, argv);
        json = args.flag("--json");
        if (args.command == "version") {
            std::cout << "Ubuntu Time Machine " UTM_VERSION << std::endl;
            return 0;
        }
        if (args.command.empty() || args.command == "help") {
            std::cout << kHelp;
            return args.command.empty() ? 2 : 0;
        }
        return App(args).run();
    } catch (const UsageError& e) {
        return fail(std::string(e.what()) + " (see --help)", 2);
    } catch (const Cancelled&) {
        return fail("Stopped", 130);
    } catch (const Json::exception& e) {
        return fail(std::string("Invalid data: ") + e.what(), 1);
    } catch (const std::exception& e) {
        return fail(e.what(), 1);
    }
}
