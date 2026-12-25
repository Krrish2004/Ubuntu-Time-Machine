/**
 * @file system_utils.hpp
 * @brief Desktop and host integration
 */
#pragma once

#include "utm/config.hpp"

namespace utm::system {

/// Runs a program without a shell; returns its exit status, or -1 if it cannot be started.
int run(const std::vector<std::string>& argv);
void notify(const std::string& title, const std::string& message, bool critical = false);
/// powerDir is a parameter for tests.
bool onBattery(const std::string& powerDir = "/sys/class/power_supply");
Json info();

} // namespace utm::system
