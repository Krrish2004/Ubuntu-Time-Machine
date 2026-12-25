#include "utm/logging.hpp"
#include "utm/util.hpp"

#include <cstdio>
#include <fcntl.h>
#include <iostream>
#include <mutex>
#include <unistd.h>

namespace utm::log {
namespace {

constexpr off_t kMaxSize = 5 * 1024 * 1024;
constexpr int kKeep = 3;

std::mutex mutex;
std::string file;
bool verboseMode = false;

void write(const char* level, const std::string& message, bool toConsole) {
    std::lock_guard<std::mutex> lock(mutex);
    if (toConsole) std::cerr << level << ": " << message << std::endl;
    if (file.empty()) return;

    struct stat st{};
    if (::stat(file.c_str(), &st) == 0 && st.st_size > kMaxSize) {
        for (int i = kKeep - 1; i >= 1; --i)
            ::rename((file + "." + std::to_string(i)).c_str(), (file + "." + std::to_string(i + 1)).c_str());
        ::rename(file.c_str(), (file + ".1").c_str());
    }
    Fd fd(::open(file.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600));
    if (!fd) return; // Logging must never break a backup.
    std::string line = formatIso(std::time(nullptr)) + " [" + std::to_string(::getpid()) + "] " + level + ": " + message + "\n";
    if (::write(fd.get(), line.data(), line.size()) < 0) return;
}

} // namespace

void init(const std::string& directory, bool verbose) {
    makeDirs(directory);
    file = directory + "/utm.log";
    verboseMode = verbose;
}
void info(const std::string& m) { write("info", m, verboseMode); }
void warn(const std::string& m) { write("warning", m, true); }
void error(const std::string& m) { write("error", m, true); }

} // namespace utm::log
