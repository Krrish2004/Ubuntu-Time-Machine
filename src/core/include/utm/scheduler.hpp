/**
 * @file scheduler.hpp
 * @brief Decides when automatic backups run, and the background service that runs them
 */
#pragma once

#include "utm/config.hpp"

namespace utm {

/// The latest moment at or before now at which the schedule wanted a backup.
std::time_t previousOccurrence(const Schedule& s, std::time_t now);
/// Missed backups (computer off, disk unplugged) are due immediately.
/// After a failed or stopped attempt there is a 30 minute pause.
bool isDue(const Schedule& s, const ProfileState& state, std::time_t now);
/// When the next automatic backup is expected; 0 if the schedule is off.
std::time_t nextRun(const Schedule& s, const ProfileState& state, std::time_t now);

/// Runs until SIGTERM.
void runDaemon(Config& config, int tickSeconds);

} // namespace utm
