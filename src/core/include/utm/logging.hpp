/**
 * @file logging.hpp
 * @brief Append-only log file with simple size-based rotation.
 *
 * Messages go to the log file and, for warnings and errors (or everything with
 * verbose), to stderr. stdout is reserved for command output.
 */
#pragma once

#include <string>

namespace utm::log {

void init(const std::string& directory, bool verbose);
void info(const std::string& message);
void warn(const std::string& message);
void error(const std::string& message);

} // namespace utm::log
