/**
 * @file config.hpp
 * @brief Backup profiles, application settings and per-profile state on disk
 *
 *   <config>/settings.json          application settings
 *   <config>/profiles/<id>.json     one file per profile
 *   <config>/state/<id>.json        last run, last success, bound destination
 *   <config>/keys/<id>              passphrase (0600) of an encrypted profile
 *   <config>/run/<id>.{lock,json,cancel}   the backup in progress
 */
#pragma once

#include <ctime>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace utm {

using Json = nlohmann::json;

enum class Frequency { Hourly, Daily, Weekly, Monthly };

struct Schedule {
    bool enabled = false;
    Frequency frequency = Frequency::Hourly;
    int hour = 2;       ///< Local time, for daily and longer schedules
    int minute = 0;
    int dayOfWeek = 0;  ///< 0 = Sunday
    int dayOfMonth = 1; ///< Clamped to the length of the month
};

struct Retention {
    bool autoDelete = true;
    int keepHourly = 24;  ///< Keep every backup of this many hours
    int keepDaily = 30;
    int keepWeekly = 52;
    int keepMonthly = 24;
    int keepYearly = 10;
};

struct Profile {
    std::string id;
    std::string name;
    std::vector<std::string> sourcePaths;
    std::string destinationPath;
    std::vector<std::string> excludePatterns;
    bool useStandardExclusions = true;
    int compressionLevel = 0; ///< 0 = store files as they are
    bool encryptionEnabled = false;
    bool verifyAfterBackup = true;
    Schedule schedule;
    Retention retention;
};

struct Settings {
    std::string theme = "system"; ///< system | light | dark
    bool startMinimized = false;
    bool closeToTray = true;
    bool showNotifications = true;
    bool pauseOnBattery = true;
    int minFreeSpaceMb = 1024;    ///< Always left free on the destination
    int reminderDays = 10;        ///< Warn after this many days without a backup; 0 = never
};

struct ProfileState {
    std::string destinationId;    ///< Identity of the disk this profile is bound to
    std::time_t lastAttempt = 0;
    std::time_t lastSuccess = 0;
    std::time_t lastReminder = 0;
    std::string lastError;
};

void to_json(Json& j, const Profile& p);
void to_json(Json& j, const Settings& s);
/// Accepts current files, v2.0 files (every value a string) and the GUI's JSON. Validates.
Profile profileFromJson(const Json& j);
Settings settingsFromJson(const Json& j, Settings base = {});

class Config {
public:
    explicit Config(std::string directory);
    static std::string defaultDirectory();

    const std::string& directory() const { return dir_; }

    std::vector<Profile> profiles() const;
    std::optional<Profile> findProfile(const std::string& idOrName) const;
    Profile requireProfile(const std::string& idOrName) const;
    /// Assigns an id when empty and returns the stored profile.
    Profile saveProfile(Profile p);
    void deleteProfile(const std::string& id);

    Settings settings() const;
    void saveSettings(const Settings& s);

    ProfileState state(const std::string& id) const;
    void saveState(const std::string& id, const ProfileState& s);

    void setPassphrase(const std::string& id, const std::string& passphrase);
    /// From UTM_PASSPHRASE, else the stored key file, else empty.
    std::string passphrase(const std::string& id) const;

    std::string runPath(const std::string& id, const std::string& suffix) const;

private:
    std::string path(const std::string& sub, const std::string& id, const std::string& ext) const;
    void importLegacyProfiles();
    std::string dir_;
};

bool isValidId(const std::string& id);

} // namespace utm
