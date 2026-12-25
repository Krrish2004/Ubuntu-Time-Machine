// Unit tests for the parts that are hard to reach through the command line.
#include "utm/backup_engine.hpp"
#include "utm/codec.hpp"
#include "utm/scheduler.hpp"
#include "utm/store.hpp"
#include "utm/system_utils.hpp"

#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <algorithm>
#include <iostream>
#include <set>
#include <unistd.h>

using namespace utm;

static int failures = 0;
#define CHECK(x) ((x) ? void() : (++failures, void(std::cerr << __FILE__ << ":" << __LINE__ << ": " #x "\n")))
#define THROWS(x) ([&] { try { x; } catch (const std::exception&) { return true; } return false; }())

static std::time_t local(int y, int mo, int d, int h = 12, int mi = 0) {
    std::tm t{};
    t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_isdst = -1;
    return std::mktime(&t);
}

static void paths() {
    CHECK(normalizePath("//a/./b//") == "/a/b");
    CHECK(normalizePath("/") == "/");
    CHECK(THROWS(normalizePath("a")));
    CHECK(THROWS(normalizePath("/a/../b")));
    CHECK(isWithin("/a/b", "/a"));
    CHECK(!isWithin("/ab", "/a"));
    CHECK(parentPath("/a") == "/");
    CHECK(parentPath("/") == "");
    CHECK(parseSnapshotName(formatSnapshotName(1700000000)) == 1700000000);
    CHECK(parseSnapshotName("20250101-000000X") == -1);
    CHECK(parseSnapshotName("latest") == -1);
}

static void retention() {
    std::vector<std::time_t> t;
    for (int day = 1; day <= 31; ++day)
        for (int h = 0; h < 24; ++h) t.push_back(local(2025, 1, day, h));
    Retention r{true, 24, 7, 0, 0, 0};
    auto gone = expired(t, r);
    // 24 hourly on the 31st, plus the last one of each of the six days before.
    CHECK(t.size() - gone.size() == 24 + 6);
    std::set<std::time_t> g(gone.begin(), gone.end());
    CHECK(!g.count(local(2025, 1, 31, 23)));
    CHECK(!g.count(local(2025, 1, 25, 23)));
    CHECK(g.count(local(2025, 1, 24, 23)));
    CHECK(g.count(local(2025, 1, 25, 22)));
    // The newest snapshot survives any policy.
    gone = expired(t, Retention{true, 0, 0, 0, 0, 0});
    CHECK(gone.size() == t.size() - 1 && std::find(gone.begin(), gone.end(), t.back()) == gone.end());
    // Old backups are not lost just because the computer was off for a year.
    CHECK(expired({local(2020, 1, 1), local(2020, 1, 2)}, Retention{}).empty());
    CHECK(expired({}, r).empty());
}

static void schedule() {
    Schedule s;
    s.enabled = true;
    const std::time_t now = local(2025, 3, 12, 10); // a Wednesday
    ProfileState st;
    CHECK(isDue(s, st, now)); // never backed up
    st.lastSuccess = st.lastAttempt = now - 58 * 60;
    CHECK(isDue(s, st, now)); // over 95 % of an hour
    st.lastSuccess = st.lastAttempt = now - 50 * 60;
    CHECK(!isDue(s, st, now));
    CHECK(nextRun(s, st, now) == st.lastSuccess + 3600);
    st.lastSuccess = 0;
    st.lastAttempt = now - 60;
    CHECK(!isDue(s, st, now)); // just failed
    CHECK(nextRun(s, st, now) == st.lastAttempt + 1800);
    CHECK(isDue(s, st, now + 1800));
    st.lastSuccess = st.lastAttempt = now + 86400;
    CHECK(isDue(s, st, now)); // clock was set back

    s.frequency = Frequency::Daily;
    s.hour = 2;
    st.lastSuccess = st.lastAttempt = local(2025, 3, 12, 2, 1);
    CHECK(!isDue(s, st, now));
    CHECK(nextRun(s, st, now) == local(2025, 3, 13, 2));
    st.lastSuccess = st.lastAttempt = local(2025, 3, 11, 2, 1);
    CHECK(isDue(s, st, now)); // computer was off at 02:00

    s.frequency = Frequency::Weekly;
    s.dayOfWeek = 0;
    CHECK(previousOccurrence(s, now) == local(2025, 3, 9, 2));
    s.dayOfWeek = 5;
    CHECK(previousOccurrence(s, now) == local(2025, 3, 7, 2));

    s.frequency = Frequency::Monthly;
    s.dayOfMonth = 31;
    CHECK(previousOccurrence(s, now) == local(2025, 2, 28, 2));
    CHECK(previousOccurrence(s, local(2025, 1, 5)) == local(2024, 12, 31, 2));
    s.enabled = false;
    CHECK(!isDue(s, {}, now) && nextRun(s, {}, now) == 0);
}

static void codec(const std::string& dir) {
    MasterKey key = unlockKey(dir + "/k.json", "correct horse", true);
    CHECK(unlockKey(dir + "/k.json", "correct horse", false) == key);
    CHECK(THROWS(unlockKey(dir + "/k.json", "wrong horse", false)));
    CHECK(THROWS(unlockKey(dir + "/none.json", "x", false)));

    for (size_t size : {size_t{0}, size_t{1}, size_t{65535}, size_t{65536}, size_t{65537}, size_t{131072}, size_t{1000000}}) {
        std::string data(size, '\0');
        for (size_t i = 0; i < size; ++i) data[i] = (i / 70000) % 2 ? '\0' : static_cast<char>(i * 31 >> 3);
        writeFileAtomic(dir + "/in", data);
        for (int mode = 0; mode < 4; ++mode) {
            CodecOptions o{mode & 1 ? 6 : 0, mode & 2 ? &key : nullptr};
            const std::string enc = dir + "/enc", out = dir + "/out";
            ::unlink(enc.c_str());
            StoredFile s;
            {
                Fd a(::open((dir + "/in").c_str(), O_RDONLY)), b(::open(enc.c_str(), O_RDWR | O_CREAT, 0600));
                s = encodeFile(a.get(), b.get(), o, nullptr);
            }
            const std::string stored = readFile(enc);
            CHECK(s.size == static_cast<std::int64_t>(size) && s.storedSize == static_cast<std::int64_t>(stored.size()));
            auto decode = [&](const std::string& content, const std::string& hash) {
                writeFileAtomic(enc, content);
                ::unlink(out.c_str());
                Fd a(::open(enc.c_str(), O_RDONLY)), b(::open(out.c_str(), O_RDWR | O_CREAT, 0600));
                decodeFile(a.get(), b.get(), o.flags(), o.key, hash, s.size, nullptr);
            };
            auto hashOf = [&](const std::string& c) {
                writeFileAtomic(enc, c);
                Fd a(::open(enc.c_str(), O_RDONLY));
                return hashFile(a.get(), nullptr);
            };
            decode(stored, s.hash);
            CHECK(readFile(out) == data);
            if (stored.empty()) continue;
            std::string bad = stored;
            bad[bad.size() / 2] ^= 1;
            CHECK(THROWS(decode(bad, s.hash)));
            CHECK(THROWS(decode(stored.substr(0, stored.size() - 1), s.hash)));
            if (mode & 2) {
                // Even with a matching checksum, encrypted data cannot be altered or cut at a chunk boundary.
                CHECK(THROWS(decode(bad, hashOf(bad))));
                if (stored.size() > 24 + 65552) {
                    const std::string cut = stored.substr(0, 24 + 65552);
                    CHECK(THROWS(decode(cut, hashOf(cut))));
                }
            }
        }
    }
}

static void profiles(const std::string& dir) {
    // As written by version 2.0: every scalar is a string.
    const Json old = Json::parse(R"({"name":"My Home","sourcePaths":["/home/a","/home/a/x"],"destinationPath":"/b","excludePatterns":"",
        "useCompression":"false","compressionLevel":"6","useEncryption":"false","verifyBackup":"true",
        "schedule":{"type":"WEEKLY","dayOfWeek":"3","enabled":"true"},"retention":{"keepDaily":"5"}})");
    Profile p = profileFromJson(old);
    CHECK(p.compressionLevel == 0 && p.schedule.frequency == Frequency::Weekly && p.schedule.dayOfWeek == 3 && p.schedule.enabled);
    CHECK(p.retention.keepDaily == 5 && p.sourcePaths.size() == 1);
    const Json base{{"name", "n"}, {"sourcePaths", {"/a"}}, {"destinationPath", "/b"}};
    auto with = [&](const char* k, Json v) { Json j = base; j[k] = v; return j; };
    CHECK(THROWS(profileFromJson(with("id", "../x"))));
    CHECK(THROWS(profileFromJson(with("name", ""))));
    CHECK(THROWS(profileFromJson(with("sourcePaths", Json::array()))));
    CHECK(THROWS(profileFromJson(with("destinationPath", "/a"))));
    CHECK(THROWS(profileFromJson(with("compressionLevel", 10))));
    CHECK(THROWS(profileFromJson(with("schedule", {{"time", "25:00"}}))));

    Config c(dir + "/cfg");
    Profile saved = c.saveProfile(profileFromJson(base));
    CHECK(isValidId(saved.id) && c.findProfile("n")->id == saved.id);
    CHECK(THROWS(c.saveProfile(profileFromJson(base)))); // duplicate name
    CHECK(Json(profileFromJson(Json(saved))) == Json(saved));
    CHECK(THROWS(c.setPassphrase(saved.id, "short")));
}

static void battery(const std::string& dir) {
    const std::string d = dir + "/power";
    CHECK(!system::onBattery(d));
    makeDirs(d + "/BAT0");
    writeFileAtomic(d + "/BAT0/type", "Battery\n");
    writeFileAtomic(d + "/BAT0/status", "Discharging\n");
    CHECK(system::onBattery(d));
    makeDirs(d + "/AC");
    writeFileAtomic(d + "/AC/type", "Mains\n");
    writeFileAtomic(d + "/AC/online", "1\n");
    CHECK(!system::onBattery(d));
}

int main() {
    ::setenv("TZ", "Europe/Berlin", 1);
    ::tzset();
    char tmpl[] = "/tmp/utm-unit-XXXXXX";
    const std::string dir = ::mkdtemp(tmpl);
    paths();
    retention();
    schedule();
    codec(dir);
    profiles(dir);
    battery(dir);
    std::filesystem::remove_all(dir);
    if (!failures) std::cout << "All unit tests passed\n";
    return failures != 0;
}
