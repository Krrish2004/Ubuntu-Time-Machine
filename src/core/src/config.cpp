#include "utm/config.hpp"
#include "utm/logging.hpp"
#include "utm/util.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <pwd.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace utm {
namespace {

// v2.0 wrote every scalar as a JSON string ("true", "6"), so reads are lenient.
bool getBool(const Json& j, const char* key, bool def) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return def;
    if (it->is_boolean()) return it->get<bool>();
    if (it->is_string()) return it->get<std::string>() == "true";
    throw Error(std::string("'") + key + "' must be true or false");
}

int getInt(const Json& j, const char* key, int def, int lo, int hi) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return def;
    long v = 0;
    if (it->is_number()) {
        v = it->get<long>();
    } else if (it->is_string()) {
        char* end = nullptr;
        const std::string s = it->get<std::string>();
        v = std::strtol(s.c_str(), &end, 10);
        if (s.empty() || *end) throw Error(std::string("'") + key + "' must be a number");
    } else {
        throw Error(std::string("'") + key + "' must be a number");
    }
    if (v < lo || v > hi)
        throw Error(std::string("'") + key + "' must be between " + std::to_string(lo) + " and " + std::to_string(hi));
    return static_cast<int>(v);
}

std::string getStr(const Json& j, const char* key, const std::string& def = "") {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return def;
    if (!it->is_string()) throw Error(std::string("'") + key + "' must be text");
    return it->get<std::string>();
}

std::vector<std::string> getList(const Json& j, const char* key) {
    std::vector<std::string> out;
    auto it = j.find(key);
    if (it == j.end() || !it->is_array()) return out; // v2.0 wrote empty lists as ""
    for (const auto& v : *it) {
        if (!v.is_string()) throw Error(std::string("'") + key + "' must be a list of text values");
        if (!v.get<std::string>().empty()) out.push_back(v.get<std::string>());
    }
    return out;
}

const Json& child(const Json& j, const char* key) {
    static const Json empty = Json::object();
    auto it = j.find(key);
    return it != j.end() && it->is_object() ? *it : empty;
}

const char* frequencyName(Frequency f) {
    switch (f) {
        case Frequency::Hourly: return "hourly";
        case Frequency::Daily: return "daily";
        case Frequency::Weekly: return "weekly";
        case Frequency::Monthly: return "monthly";
    }
    return "hourly";
}

Frequency parseFrequency(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    if (s == "hourly") return Frequency::Hourly;
    if (s == "daily" || s == "custom") return Frequency::Daily;
    if (s == "weekly") return Frequency::Weekly;
    if (s == "monthly") return Frequency::Monthly;
    throw Error("Unknown schedule frequency: " + s);
}

std::string slug(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if (c < 128 && std::isalnum(c)) out += static_cast<char>(std::tolower(c));
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out.empty() ? "profile" : out.substr(0, 40);
}

} // namespace

bool isValidId(const std::string& id) {
    return !id.empty() && id.size() <= 64 && std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return c < 128 && (std::isalnum(c) || c == '-' || c == '_');
    });
}

void to_json(Json& j, const Profile& p) {
    char time[8];
    std::snprintf(time, sizeof time, "%02d:%02d", p.schedule.hour % 100, p.schedule.minute % 100);
    j = Json{{"id", p.id},
             {"name", p.name},
             {"sourcePaths", p.sourcePaths},
             {"destinationPath", p.destinationPath},
             {"excludePatterns", p.excludePatterns},
             {"useStandardExclusions", p.useStandardExclusions},
             {"compressionLevel", p.compressionLevel},
             {"encryptionEnabled", p.encryptionEnabled},
             {"verifyAfterBackup", p.verifyAfterBackup},
             {"schedule",
              {{"enabled", p.schedule.enabled},
               {"frequency", frequencyName(p.schedule.frequency)},
               {"time", time},
               {"dayOfWeek", p.schedule.dayOfWeek},
               {"dayOfMonth", p.schedule.dayOfMonth}}},
             {"retention",
              {{"autoDelete", p.retention.autoDelete},
               {"keepHourly", p.retention.keepHourly},
               {"keepDaily", p.retention.keepDaily},
               {"keepWeekly", p.retention.keepWeekly},
               {"keepMonthly", p.retention.keepMonthly},
               {"keepYearly", p.retention.keepYearly}}}};
}

Profile profileFromJson(const Json& j) {
    if (!j.is_object()) throw Error("Profile must be a JSON object");
    Profile p;
    p.id = getStr(j, "id");
    if (!p.id.empty() && !isValidId(p.id)) throw Error("Invalid profile id: " + p.id);
    p.name = getStr(j, "name");
    if (p.name.empty()) throw Error("The profile needs a name");

    for (const auto& s : getList(j, "sourcePaths")) p.sourcePaths.push_back(normalizePath(s));
    if (p.sourcePaths.empty()) throw Error("Choose at least one folder to back up");
    // A source inside another source would be backed up twice.
    std::sort(p.sourcePaths.begin(), p.sourcePaths.end());
    std::vector<std::string> roots;
    for (const auto& s : p.sourcePaths) {
        if (std::none_of(roots.begin(), roots.end(), [&](const std::string& r) { return isWithin(s, r); }))
            roots.push_back(s);
    }
    p.sourcePaths = roots;

    p.destinationPath = normalizePath(getStr(j, "destinationPath"));
    for (const auto& s : p.sourcePaths)
        if (p.destinationPath == s) throw Error("The backup destination must differ from the folder being backed up");

    p.excludePatterns = getList(j, "excludePatterns");
    p.useStandardExclusions = getBool(j, "useStandardExclusions", true);
    p.compressionLevel = getInt(j, "compressionLevel", 0, 0, 9);
    if (!getBool(j, "useCompression", true)) p.compressionLevel = 0; // v2.0
    p.encryptionEnabled = getBool(j, "encryptionEnabled", getBool(j, "useEncryption", false));
    p.verifyAfterBackup = getBool(j, "verifyAfterBackup", getBool(j, "verifyBackup", true));

    const Json& s = child(j, "schedule");
    p.schedule.enabled = getBool(s, "enabled", false);
    p.schedule.frequency = parseFrequency(getStr(s, "frequency", getStr(s, "type", "hourly")));
    p.schedule.dayOfWeek = getInt(s, "dayOfWeek", 0, 0, 6);
    p.schedule.dayOfMonth = getInt(s, "dayOfMonth", 1, 1, 31);
    const std::string time = getStr(s, "time", "02:00");
    char extra = 0;
    if (std::sscanf(time.c_str(), "%2d:%2d%c", &p.schedule.hour, &p.schedule.minute, &extra) != 2 ||
        p.schedule.hour < 0 || p.schedule.hour > 23 || p.schedule.minute < 0 || p.schedule.minute > 59)
        throw Error("Schedule time must look like 02:00");

    const Json& r = child(j, "retention");
    const Retention d;
    p.retention.autoDelete = getBool(r, "autoDelete", d.autoDelete);
    p.retention.keepHourly = getInt(r, "keepHourly", d.keepHourly, 0, 100000);
    p.retention.keepDaily = getInt(r, "keepDaily", d.keepDaily, 0, 100000);
    p.retention.keepWeekly = getInt(r, "keepWeekly", d.keepWeekly, 0, 100000);
    p.retention.keepMonthly = getInt(r, "keepMonthly", d.keepMonthly, 0, 100000);
    p.retention.keepYearly = getInt(r, "keepYearly", d.keepYearly, 0, 100000);
    return p;
}

void to_json(Json& j, const Settings& s) {
    j = Json{{"theme", s.theme},
             {"startMinimized", s.startMinimized},
             {"closeToTray", s.closeToTray},
             {"showNotifications", s.showNotifications},
             {"pauseOnBattery", s.pauseOnBattery},
             {"minFreeSpaceMb", s.minFreeSpaceMb},
             {"reminderDays", s.reminderDays}};
}

Settings settingsFromJson(const Json& j, Settings s) {
    if (!j.is_object()) throw Error("Settings must be a JSON object");
    s.theme = getStr(j, "theme", s.theme);
    if (s.theme != "system" && s.theme != "light" && s.theme != "dark") throw Error("Unknown theme: " + s.theme);
    s.startMinimized = getBool(j, "startMinimized", s.startMinimized);
    s.closeToTray = getBool(j, "closeToTray", s.closeToTray);
    s.showNotifications = getBool(j, "showNotifications", s.showNotifications);
    s.pauseOnBattery = getBool(j, "pauseOnBattery", s.pauseOnBattery);
    s.minFreeSpaceMb = getInt(j, "minFreeSpaceMb", s.minFreeSpaceMb, 0, 100000000);
    s.reminderDays = getInt(j, "reminderDays", s.reminderDays, 0, 3650);
    return s;
}

static std::string homeDirectory() {
    if (const char* h = std::getenv("HOME"); h && *h) return h;
    if (const passwd* pw = ::getpwuid(::getuid())) return pw->pw_dir;
    throw Error("Cannot determine the home directory");
}

std::string Config::defaultDirectory() {
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x == '/') return std::string(x) + "/ubuntu-time-machine";
    return homeDirectory() + "/.config/ubuntu-time-machine";
}

Config::Config(std::string directory) : dir_(std::move(directory)) {
    const bool fresh = !fs::exists(dir_ + "/profiles");
    for (const char* sub : {"", "/profiles", "/state", "/keys", "/run"}) makeDirs(dir_ + sub);
    if (fresh && dir_ == defaultDirectory()) importLegacyProfiles();
}

// v2.0 kept profiles in ~/.local/share/ubuntu-time-machine/ubuntu-time-machine/profiles.
void Config::importLegacyProfiles() {
    const char* x = std::getenv("XDG_DATA_HOME");
    std::string old = (x && *x ? std::string(x) : homeDirectory() + "/.local/share") +
                      "/ubuntu-time-machine/ubuntu-time-machine/profiles";
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(old, ec)) {
        if (e.path().extension() != ".json") continue;
        try {
            Profile p = profileFromJson(Json::parse(readFile(e.path().string())));
            p.id.clear();
            saveProfile(p);
            log::info("Imported profile '" + p.name + "' from version 2.0");
        } catch (const std::exception& ex) {
            log::warn("Could not import " + e.path().string() + ": " + ex.what());
        }
    }
}

std::string Config::path(const std::string& sub, const std::string& id, const std::string& ext) const {
    if (!isValidId(id)) throw Error("Invalid profile id: " + id);
    return dir_ + "/" + sub + "/" + id + ext;
}

std::string Config::runPath(const std::string& id, const std::string& suffix) const { return path("run", id, suffix); }

std::vector<Profile> Config::profiles() const {
    std::vector<Profile> out;
    for (const auto& e : fs::directory_iterator(dir_ + "/profiles")) {
        if (e.path().extension() != ".json") continue;
        try {
            Profile p = profileFromJson(Json::parse(readFile(e.path().string())));
            p.id = e.path().stem().string();
            if (isValidId(p.id)) out.push_back(std::move(p));
        } catch (const std::exception& ex) {
            log::error("Ignoring damaged profile " + e.path().string() + ": " + ex.what());
        }
    }
    std::sort(out.begin(), out.end(), [](const Profile& a, const Profile& b) { return a.name < b.name; });
    return out;
}

std::optional<Profile> Config::findProfile(const std::string& idOrName) const {
    auto all = profiles();
    for (auto& p : all)
        if (p.id == idOrName) return p;
    for (auto& p : all)
        if (p.name == idOrName) return p;
    return std::nullopt;
}

Profile Config::requireProfile(const std::string& idOrName) const {
    auto p = findProfile(idOrName);
    if (!p) throw Error("Profile not found: " + idOrName);
    return *p;
}

Profile Config::saveProfile(Profile p) {
    const auto all = profiles();
    for (const auto& o : all)
        if (o.name == p.name && o.id != p.id) throw Error("Another profile is already named '" + p.name + "'");
    if (p.id.empty()) {
        // The random suffix keeps two computers sharing one disk out of each other's folders.
        p.id = slug(p.name) + "-" + randomHex(4);
    }
    for (const auto& o : all) {
        if (o.id == p.id && o.destinationPath != p.destinationPath) {
            ProfileState s = state(p.id);
            s.destinationId.clear();
            s.lastSuccess = 0;
            saveState(p.id, s);
        }
    }
    writeFileAtomic(path("profiles", p.id, ".json"), Json(p).dump(2, ' ', false, Json::error_handler_t::replace) + "\n");
    return p;
}

void Config::deleteProfile(const std::string& id) {
    if (::unlink(path("profiles", id, ".json").c_str()) != 0) throw SysError("Cannot delete profile " + id, errno);
    ::unlink(path("state", id, ".json").c_str());
    ::unlink(path("keys", id, "").c_str());
}

Settings Config::settings() const {
    const std::string file = dir_ + "/settings.json";
    if (!fs::exists(file)) return {};
    try {
        return settingsFromJson(Json::parse(readFile(file)));
    } catch (const std::exception& e) {
        log::warn("Using default settings, " + file + " is damaged: " + e.what());
        return {};
    }
}

void Config::saveSettings(const Settings& s) { writeFileAtomic(dir_ + "/settings.json", Json(s).dump(2) + "\n"); }

ProfileState Config::state(const std::string& id) const {
    ProfileState s;
    const std::string file = path("state", id, ".json");
    if (!fs::exists(file)) return s;
    try {
        const Json j = Json::parse(readFile(file));
        s.destinationId = j.value("destinationId", "");
        s.lastAttempt = j.value("lastAttempt", std::time_t{0});
        s.lastSuccess = j.value("lastSuccess", std::time_t{0});
        s.lastReminder = j.value("lastReminder", std::time_t{0});
        s.lastError = j.value("lastError", "");
    } catch (const std::exception& e) {
        // Do not fall back to an unbound state: that would disable the wrong-disk check.
        throw Error("State file " + file + " is damaged: " + e.what());
    }
    return s;
}

void Config::saveState(const std::string& id, const ProfileState& s) {
    writeFileAtomic(path("state", id, ".json"),
                    Json{{"destinationId", s.destinationId},
                         {"lastAttempt", s.lastAttempt},
                         {"lastSuccess", s.lastSuccess},
                         {"lastReminder", s.lastReminder},
                         {"lastError", s.lastError}}
                            .dump(2, ' ', false, Json::error_handler_t::replace) + "\n");
}

void Config::setPassphrase(const std::string& id, const std::string& passphrase) {
    if (passphrase.size() < 8) throw Error("The passphrase must have at least 8 characters");
    writeFileAtomic(path("keys", id, ""), passphrase);
}

std::string Config::passphrase(const std::string& id) const {
    if (const char* p = std::getenv("UTM_PASSPHRASE"); p && *p) return p;
    const std::string file = path("keys", id, "");
    return fs::exists(file) ? readFile(file) : "";
}

} // namespace utm
