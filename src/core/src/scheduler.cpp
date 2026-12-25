#include "utm/scheduler.hpp"
#include "utm/backup_engine.hpp"
#include "utm/logging.hpp"
#include "utm/system_utils.hpp"

#include <algorithm>
#include <chrono>
#include <set>
#include <thread>

namespace utm {
namespace {

constexpr std::time_t kHour = 3600;
constexpr std::time_t kRetryAfter = 30 * 60;

int daysInMonth(int year, int month) { // month 0-11, tm_year style year
    std::tm t{};
    t.tm_year = year;
    t.tm_mon = month + 1;
    t.tm_mday = 0; // The day before the 1st of the next month
    t.tm_hour = 12;
    t.tm_isdst = -1;
    std::mktime(&t);
    return t.tm_mday;
}

/// The scheduled time in the current period, moved by a number of periods.
std::time_t occurrence(const Schedule& s, std::time_t now, int offset) {
    std::tm t{};
    localtime_r(&now, &t);
    t.tm_hour = s.hour;
    t.tm_min = s.minute;
    t.tm_sec = 0;
    t.tm_isdst = -1;
    switch (s.frequency) {
        case Frequency::Hourly: break;
        case Frequency::Daily: t.tm_mday += offset; break;
        case Frequency::Weekly: t.tm_mday += s.dayOfWeek - t.tm_wday + 7 * offset; break;
        case Frequency::Monthly: {
            int m = t.tm_year * 12 + t.tm_mon + offset;
            t.tm_year = m / 12;
            t.tm_mon = m % 12;
            t.tm_mday = std::min(s.dayOfMonth, daysInMonth(t.tm_year, t.tm_mon));
            break;
        }
    }
    return std::mktime(&t);
}

} // namespace

std::time_t previousOccurrence(const Schedule& s, std::time_t now) {
    const std::time_t current = occurrence(s, now, 0);
    return current <= now ? current : occurrence(s, now, -1);
}

bool isDue(const Schedule& s, const ProfileState& state, std::time_t now) {
    if (!s.enabled) return false;
    // A clock that was set back must not stop backups until it catches up again.
    const std::time_t success = state.lastSuccess > now ? 0 : state.lastSuccess;
    const std::time_t attempt = state.lastAttempt > now ? 0 : state.lastAttempt;
    if (attempt > success && now - attempt < kRetryAfter) return false;
    // 95 %: checks are periodic, and a slightly early backup beats drifting later every hour.
    if (s.frequency == Frequency::Hourly) return now - success >= kHour * 95 / 100;
    return success < previousOccurrence(s, now);
}

std::time_t nextRun(const Schedule& s, const ProfileState& state, std::time_t now) {
    if (!s.enabled) return 0;
    if (isDue(s, state, now)) return now;
    if (state.lastAttempt > state.lastSuccess && now - state.lastAttempt < kRetryAfter) {
        const std::time_t retry = state.lastAttempt + kRetryAfter;
        if (isDue(s, state, retry)) return retry;
    }
    if (s.frequency == Frequency::Hourly) return state.lastSuccess + kHour;
    const std::time_t current = occurrence(s, now, 0);
    return current > now ? current : occurrence(s, now, 1);
}

void runDaemon(Config& config, int tickSeconds) {
    log::info("Backup service started");
    std::set<std::string> waiting; // Profiles whose "skipped" reason was already logged

    while (!g_stop) {
        // Everything is re-read each time, so changes made in the app apply at once.
        const Settings settings = config.settings();
        for (const Profile& p : config.profiles()) {
            if (g_stop) break;
            try {
                const std::time_t now = std::time(nullptr);
                ProfileState state = config.state(p.id);
                if (p.schedule.enabled && settings.reminderDays > 0 && state.lastSuccess > 0 &&
                    now - state.lastSuccess > settings.reminderDays * 24 * kHour && now - state.lastReminder > 24 * kHour) {
                    state.lastReminder = now;
                    config.saveState(p.id, state);
                    system::notify("No recent backup", "'" + p.name + "' has not been backed up for " +
                                   std::to_string((now - state.lastSuccess) / (24 * kHour)) + " days. Connect the backup disk.", true);
                }
                if (!isDue(p.schedule, state, now)) continue;

                std::string reason;
                if (settings.pauseOnBattery && system::onBattery()) reason = "running on battery";
                else Store::connected(p, state, &reason);
                if (!reason.empty()) {
                    if (waiting.insert(p.id).second) log::info("Backup of '" + p.name + "' is waiting: " + reason);
                    continue;
                }
                waiting.erase(p.id);
                if (RunLock::isRunning(config, p.id)) continue;

                const Json info = runBackup(config, p, {}, nullptr);
                if (settings.showNotifications && info["status"] == "partial")
                    system::notify("Backup finished with problems", "'" + p.name + "': " +
                                   std::to_string(info["errorCount"].get<long>()) + " items could not be read.");
            } catch (const Cancelled&) {
            } catch (const std::exception& e) {
                log::error("Backup of '" + p.name + "' failed: " + e.what());
                if (settings.showNotifications) system::notify("Backup failed", "'" + p.name + "': " + e.what(), true);
            }
        }
        for (int i = 0; i < tickSeconds * 4 && !g_stop; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    log::info("Backup service stopped");
}

} // namespace utm
