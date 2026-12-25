#include "utm/util.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <openssl/rand.h>
#include <unistd.h>

namespace utm {

SysError::SysError(const std::string& what, int err)
    : Error(what + ": " + std::strerror(err)), code(err) {}

Fd& Fd::operator=(Fd&& o) noexcept {
    if (this != &o) {
        reset();
        fd_ = o.fd_;
        o.fd_ = -1;
    }
    return *this;
}

void Fd::reset() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
}

std::string toHex(const unsigned char* data, size_t len) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

std::vector<unsigned char> fromHex(const std::string& hex) {
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        throw Error("Invalid hexadecimal data");
    };
    if (hex.size() % 2) throw Error("Invalid hexadecimal data");
    std::vector<unsigned char> out(hex.size() / 2);
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<unsigned char>(nibble(hex[2 * i]) << 4 | nibble(hex[2 * i + 1]));
    return out;
}

std::string randomHex(size_t bytes) {
    std::vector<unsigned char> buf(bytes);
    if (RAND_bytes(buf.data(), static_cast<int>(bytes)) != 1) throw Error("No secure random data available");
    return toHex(buf.data(), bytes);
}

std::string formatSnapshotName(std::time_t t) {
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%SZ", &tm);
    return buf;
}

std::time_t parseSnapshotName(const std::string& name) {
    if (name.size() != 16) return -1;
    std::tm tm{};
    const char* end = strptime(name.c_str(), "%Y%m%d-%H%M%SZ", &tm);
    if (!end || *end) return -1;
    return timegm(&tm);
}

std::string formatIso(std::time_t t) {
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

std::string parentPath(const std::string& p) {
    if (p == "/") return "";
    auto pos = p.rfind('/');
    return pos == 0 ? "/" : p.substr(0, pos);
}

std::string baseName(const std::string& p) {
    return p == "/" ? "/" : p.substr(p.rfind('/') + 1);
}

std::string joinPath(const std::string& dir, std::string_view name) {
    std::string out = dir;
    if (out.empty() || out.back() != '/') out += '/';
    out += name;
    return out;
}

bool isWithin(const std::string& path, const std::string& root) {
    if (root == "/") return true;
    return path.compare(0, root.size(), root) == 0 && (path.size() == root.size() || path[root.size()] == '/');
}

std::string normalizePath(const std::string& path) {
    if (path.empty() || path[0] != '/') throw Error("Path must be absolute: '" + path + "'");
    if (path.find('\0') != std::string::npos) throw Error("Path contains a NUL byte");
    std::string out;
    size_t i = 0;
    while (i < path.size()) {
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        std::string part = path.substr(i, j - i);
        if (part == "..") throw Error("Path must not contain '..': " + path);
        if (!part.empty() && part != ".") out += "/" + part;
        i = j + 1;
    }
    return out.empty() ? "/" : out;
}

std::string readFile(const std::string& path) {
    Fd fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    if (!fd) throw SysError("Cannot read " + path, errno);
    std::string out;
    char buf[65536];
    for (;;) {
        ssize_t n = ::read(fd.get(), buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) throw SysError("Cannot read " + path, errno);
        if (n == 0) return out;
        out.append(buf, static_cast<size_t>(n));
    }
}

void writeAll(int fd, const void* data, size_t len, const std::string& what) {
    auto p = static_cast<const char*>(data);
    while (len) {
        ssize_t n = ::write(fd, p, len);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) throw SysError("Cannot write " + what, errno);
        p += n;
        len -= static_cast<size_t>(n);
    }
}

void writeFileAtomic(const std::string& path, const std::string& content, mode_t mode) {
    std::string tmp = path + ".tmp-" + randomHex(4);
    try {
        Fd fd(::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode));
        if (!fd) throw SysError("Cannot create " + tmp, errno);
        writeAll(fd.get(), content.data(), content.size(), path);
        if (::fsync(fd.get()) != 0) throw SysError("Cannot sync " + path, errno);
        if (::rename(tmp.c_str(), path.c_str()) != 0) throw SysError("Cannot replace " + path, errno);
    } catch (...) {
        ::unlink(tmp.c_str());
        throw;
    }
}

void makeDirs(const std::string& path, mode_t mode) {
    if (path.empty() || path == "/") return;
    struct stat st{};
    if (::stat(path.c_str(), &st) == 0) {
        if (S_ISDIR(st.st_mode)) return;
        throw SysError("Cannot create directory " + path, ENOTDIR);
    }
    makeDirs(std::filesystem::path(path).parent_path().string(), mode);
    if (::mkdir(path.c_str(), mode) != 0 && errno != EEXIST) throw SysError("Cannot create directory " + path, errno);
}

} // namespace utm
