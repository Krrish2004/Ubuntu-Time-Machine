#include "utm/manifest.hpp"
#include "utm/util.hpp"

#include <nlohmann/json.hpp>
#include <sqlite3.h>

namespace utm {

#define UTM_COLUMNS "path,type,size,mtime,ctime,mode,uid,gid,hash,stored_size,codec,target,xattrs,copied"

struct Manifest::Stmt {
    sqlite3_stmt* s = nullptr;
    ~Stmt() { sqlite3_finalize(s); }
};

namespace {

// Paths are bound as blobs: Linux file names are bytes, not necessarily UTF-8.
void bindBytes(sqlite3_stmt* s, int i, const std::string& v) {
    sqlite3_bind_blob(s, i, v.data() ? v.data() : "", static_cast<int>(v.size()), SQLITE_TRANSIENT);
}
std::string bytes(sqlite3_stmt* s, int i) {
    auto p = static_cast<const char*>(sqlite3_column_blob(s, i));
    return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(s, i))) : std::string();
}

std::string packXattrs(const std::map<std::string, std::string>& x) {
    if (x.empty()) return "";
    nlohmann::json j = nlohmann::json::object();
    for (const auto& [k, v] : x) j[k] = toHex(reinterpret_cast<const unsigned char*>(v.data()), v.size());
    return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}
std::map<std::string, std::string> unpackXattrs(const std::string& s) {
    std::map<std::string, std::string> out;
    if (s.empty()) return out;
    const auto j = nlohmann::json::parse(s);
    for (const auto& [k, v] : j.items()) {
        auto b = fromHex(v.get<std::string>());
        out[k] = std::string(b.begin(), b.end());
    }
    return out;
}

std::string fileUri(const std::string& path) {
    std::string out = "file:";
    for (unsigned char c : path) {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.') out += static_cast<char>(c);
        else {
            out += '%';
            out += toHex(&c, 1);
        }
    }
    return out + "?immutable=1";
}

} // namespace

void Manifest::fail(const std::string& what) const {
    const int code = sqlite3_errcode(db_);
    const std::string msg = what + " (" + file_ + "): " + sqlite3_errmsg(db_);
    if ((code & 0xff) == SQLITE_FULL) throw SysError(msg, ENOSPC);
    throw Error(msg);
}

Manifest::Manifest(const std::string& file, Mode mode) : file_(file) {
    int rc = mode == Mode::ReadOnly
                 ? sqlite3_open_v2(fileUri(file).c_str(), &db_, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr)
                 : sqlite3_open_v2(file.c_str(), &db_,
                                   SQLITE_OPEN_READWRITE | (mode == Mode::Create ? SQLITE_OPEN_CREATE : 0), nullptr);
    try {
        if (rc != SQLITE_OK) fail("Cannot open the backup index");
        if (mode == Mode::Create) {
            exec("PRAGMA journal_mode=TRUNCATE");
            exec("CREATE TABLE entries(path BLOB PRIMARY KEY, parent BLOB NOT NULL, type TEXT NOT NULL, size INTEGER,"
                 " mtime INTEGER, ctime INTEGER, mode INTEGER, uid INTEGER, gid INTEGER, hash TEXT,"
                 " stored_size INTEGER, codec INTEGER, target BLOB, xattrs TEXT, copied INTEGER) WITHOUT ROWID");
            exec("CREATE INDEX by_parent ON entries(parent)");
            exec("PRAGMA user_version=1");
            exec("BEGIN");
            if (sqlite3_prepare_v2(db_, "INSERT OR REPLACE INTO entries(" UTM_COLUMNS ",parent) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                                   -1, &insert_, nullptr) != SQLITE_OK)
                fail("Cannot prepare the backup index");
        }
        if (sqlite3_prepare_v2(db_, "SELECT " UTM_COLUMNS " FROM entries WHERE path=?", -1, &get_, nullptr) != SQLITE_OK)
            fail("Cannot read the backup index");
    } catch (...) {
        sqlite3_finalize(insert_);
        sqlite3_finalize(get_);
        sqlite3_close(db_);
        throw;
    }
}

Manifest::~Manifest() {
    sqlite3_finalize(insert_);
    sqlite3_finalize(get_);
    sqlite3_close(db_);
}

void Manifest::exec(const char* sql) {
    if (sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) != SQLITE_OK) fail("Cannot write the backup index");
}

Manifest::Stmt Manifest::prepare(const char* sql) const {
    Stmt s;
    if (sqlite3_prepare_v2(db_, sql, -1, &s.s, nullptr) != SQLITE_OK) fail("Cannot read the backup index");
    return s;
}

void Manifest::add(const Entry& e) {
    sqlite3_stmt* s = insert_;
    bindBytes(s, 1, e.path);
    sqlite3_bind_text(s, 2, &e.type, 1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(s, 3, e.size);
    sqlite3_bind_int64(s, 4, e.mtimeNs);
    sqlite3_bind_int64(s, 5, e.ctimeNs);
    sqlite3_bind_int64(s, 6, e.mode);
    sqlite3_bind_int64(s, 7, e.uid);
    sqlite3_bind_int64(s, 8, e.gid);
    sqlite3_bind_text(s, 9, e.hash.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(s, 10, e.storedSize);
    sqlite3_bind_int(s, 11, e.codec);
    bindBytes(s, 12, e.target);
    const std::string x = packXattrs(e.xattrs);
    sqlite3_bind_text(s, 13, x.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(s, 14, e.copied);
    bindBytes(s, 15, parentPath(e.path));
    const int rc = sqlite3_step(s);
    sqlite3_reset(s);
    if (rc != SQLITE_DONE) fail("Cannot write the backup index");
}

void Manifest::commit() {
    exec("COMMIT");
    exec("BEGIN");
}

Entry Manifest::row(sqlite3_stmt* s) {
    Entry e;
    e.path = bytes(s, 0);
    const std::string t = bytes(s, 1);
    e.type = t.empty() ? 'f' : t[0];
    e.size = sqlite3_column_int64(s, 2);
    e.mtimeNs = sqlite3_column_int64(s, 3);
    e.ctimeNs = sqlite3_column_int64(s, 4);
    e.mode = static_cast<std::uint32_t>(sqlite3_column_int64(s, 5)) & 07777;
    e.uid = static_cast<std::uint32_t>(sqlite3_column_int64(s, 6));
    e.gid = static_cast<std::uint32_t>(sqlite3_column_int64(s, 7));
    e.hash = bytes(s, 8);
    e.storedSize = sqlite3_column_int64(s, 9);
    e.codec = sqlite3_column_int(s, 10);
    e.target = bytes(s, 11);
    e.xattrs = unpackXattrs(bytes(s, 12));
    e.copied = sqlite3_column_int(s, 13) != 0;
    // The disk may have been modified elsewhere: never let a stored path escape its root.
    if (normalizePath(e.path) != e.path) throw Error("The backup index contains an invalid path");
    return e;
}

std::optional<Entry> Manifest::get(const std::string& path) const {
    bindBytes(get_, 1, path);
    const int rc = sqlite3_step(get_);
    std::optional<Entry> out;
    if (rc == SQLITE_ROW) out = row(get_);
    sqlite3_reset(get_);
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) fail("Cannot read the backup index");
    return out;
}

std::vector<Entry> Manifest::children(const std::string& directory) const {
    std::vector<Entry> out;
    Stmt s = prepare("SELECT " UTM_COLUMNS " FROM entries WHERE parent=? ORDER BY path");
    bindBytes(s.s, 1, directory);
    int rc;
    while ((rc = sqlite3_step(s.s)) == SQLITE_ROW) out.push_back(row(s.s));
    if (rc != SQLITE_DONE) fail("Cannot read the backup index");
    return out;
}

void Manifest::forSubtree(const std::string& path, const std::function<void(const Entry&)>& fn) const {
    if (auto e = get(path)) fn(*e);
    // Everything below "/a/b" sorts between "/a/b/" and "/a/b0" ('0' follows '/').
    const std::string base = path == "/" ? "" : path;
    Stmt s = prepare("SELECT " UTM_COLUMNS " FROM entries WHERE path>? AND path<? ORDER BY path");
    bindBytes(s.s, 1, base + "/");
    bindBytes(s.s, 2, base + "0");
    int rc;
    while ((rc = sqlite3_step(s.s)) == SQLITE_ROW) fn(row(s.s));
    if (rc != SQLITE_DONE) fail("Cannot read the backup index");
}

void Manifest::forStoredFiles(bool copiedOnly, const std::function<void(const Entry&)>& fn) const {
    Stmt s = prepare(copiedOnly ? "SELECT " UTM_COLUMNS " FROM entries WHERE type='f' AND copied=1 ORDER BY path"
                                : "SELECT " UTM_COLUMNS " FROM entries WHERE type='f' ORDER BY path");
    int rc;
    while ((rc = sqlite3_step(s.s)) == SQLITE_ROW) fn(row(s.s));
    if (rc != SQLITE_DONE) fail("Cannot read the backup index");
}

} // namespace utm
