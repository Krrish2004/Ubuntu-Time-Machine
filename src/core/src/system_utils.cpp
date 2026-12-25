#include "utm/system_utils.hpp"
#include "utm/util.hpp"

#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace utm::system {

int run(const std::vector<std::string>& argv) {
    std::vector<char*> args;
    for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int rc = posix_spawnp(&pid, args[0], &actions, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (rc != 0) return -1;
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void notify(const std::string& title, const std::string& message, bool critical) {
    run({"notify-send", "--app-name=Ubuntu Time Machine", "--icon=ubuntu-time-machine",
         critical ? "--urgency=critical" : "--urgency=normal", "--", title, message});
}

static std::string firstLine(const std::filesystem::path& p) {
    std::ifstream f(p);
    std::string s;
    std::getline(f, s);
    return s;
}

bool onBattery(const std::string& powerDir) {
    bool discharging = false;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(powerDir, ec)) {
        const std::string type = firstLine(e.path() / "type");
        if ((type == "Mains" || type == "USB") && firstLine(e.path() / "online") == "1") return false;
        // "Device" is the battery of a mouse or headset.
        if (type == "Battery" && firstLine(e.path() / "scope") != "Device" && firstLine(e.path() / "status") == "Discharging")
            discharging = true;
    }
    return discharging;
}

Json info() {
    char host[256] = "";
    ::gethostname(host, sizeof host - 1);
    std::string os = "Linux", line;
    std::ifstream f("/etc/os-release");
    while (std::getline(f, line)) {
        if (line.rfind("PRETTY_NAME=", 0) != 0) continue;
        os = line.substr(12);
        if (os.size() > 1 && os.front() == '"') os = os.substr(1, os.size() - 2);
    }
    return Json{{"hostname", host}, {"os", os}, {"coreVersion", UTM_VERSION}, {"onBattery", onBattery()}};
}

} // namespace utm::system
