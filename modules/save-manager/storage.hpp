#pragma once
#include "core.hpp"
#include <winsqlite/winsqlite3.h>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <vector>
#pragma comment(lib, "winsqlite3.lib")

namespace sm {
namespace fs = std::filesystem;
using namespace linked_saves;
using Row = std::vector<std::string>;
inline std::recursive_mutex writer;
inline void require(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}
inline fs::path home(const fs::path& profile) {
    require(profile.is_absolute() && profile.has_filename(), "Invalid active profile");
    return profile / L"save-manager";
}
inline fs::path database(const fs::path& profile) { return home(profile) / "save-manager.sqlite3"; }

struct Connection {
    sqlite3* handle = nullptr;
    explicit Connection(const fs::path& file) {
        if (sqlite3_open16(file.c_str(), &handle) != SQLITE_OK) {
            sqlite3_close(handle);
            throw std::runtime_error("Cannot open Save Manager database");
        }
        sqlite3_busy_timeout(handle, 1500);
    }
    Connection(const Connection&) = delete;
    ~Connection() { sqlite3_close(handle); }
};
struct Statement {
    sqlite3_stmt* ptr = nullptr;
    ~Statement() { sqlite3_finalize(ptr); }
};
class Store {
    std::unique_lock<std::recursive_mutex> lock{writer};
    fs::path root;
    static fs::path prepare(const fs::path& profile) {
        fs::create_directories(home(profile));
        const auto file = database(profile);
        if (!fs::exists(file) && fs::exists(home(profile)/"profile.id"))
            throw std::runtime_error("Missing database. Restore the matching Save Manager backup.");
        return file;
    }
    Connection db;
public:
    void cancel_checkpoint(const Id& id) {
        if(!sqlite3_get_autocommit(db.handle)) sql("ROLLBACK");
        sql("DELETE FROM pending WHERE id=?",{id});
    }
    std::vector<Row> sql(const char* query, const Row& args = {}) {
        Statement s;
        if (sqlite3_prepare_v2(db.handle, query, -1, &s.ptr, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(db.handle));
        require(sqlite3_bind_parameter_count(s.ptr) == static_cast<int>(args.size()), "SQL argument count");
        int i = 0;
        for (const auto& v : args)
            require(sqlite3_bind_text(s.ptr, ++i, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT) == SQLITE_OK,
                    "Cannot bind record");
        std::vector<Row> rows;
        for (;;) {
            const int step = sqlite3_step(s.ptr);
            if (step == SQLITE_DONE) return rows;
            require(step == SQLITE_ROW, sqlite3_errmsg(db.handle));
            Row row;
            for (int col = 0; col < sqlite3_column_count(s.ptr); ++col) {
                const auto* p = sqlite3_column_text(s.ptr, col);
                row.emplace_back(p ? reinterpret_cast<const char*>(p) : "", sqlite3_column_bytes(s.ptr,col));
            }
            rows.push_back(std::move(row));
        }
    }
    std::string profile_id;
    explicit Store(const fs::path& profile) : root(home(profile)), db(prepare(profile)) {
        sql("PRAGMA foreign_keys=ON");
        sql("PRAGMA synchronous=FULL");
        const auto schema = sql("PRAGMA user_version")[0][0];
        require(schema == "0" || schema == "1", "Unsupported Save Manager database version");
        if (schema == "0") {
            require(!fs::exists(root/"profile.id"), "Empty database. Recovery required.");
            sql("BEGIN IMMEDIATE");
            sql("CREATE TABLE profile(id TEXT PRIMARY KEY)");
            sql("INSERT INTO profile VALUES(?)",{new_id()});
            sql("CREATE TABLE registry(name TEXT PRIMARY KEY,payload TEXT NOT NULL)");
            sql("CREATE TABLE plays(id TEXT PRIMARY KEY,run TEXT,member TEXT)");
            sql("CREATE TABLE checkpoints(id TEXT PRIMARY KEY,play TEXT REFERENCES plays(id),file TEXT,seq INTEGER UNIQUE)");
            sql("CREATE TABLE pending(id TEXT PRIMARY KEY,play TEXT,session TEXT,run TEXT,member TEXT,filename TEXT,map TEXT,name TEXT)");
            sql("CREATE TABLE records(owner TEXT,module TEXT,k TEXT,version INTEGER,revision INTEGER,payload TEXT,PRIMARY KEY(owner,module,k))");
            sql("CREATE TABLE journal(id TEXT PRIMARY KEY,status TEXT,effect TEXT,request TEXT)");
            sql("CREATE TABLE changes(id TEXT REFERENCES journal(id),owner TEXT,module TEXT,k TEXT,version INTEGER,revision INTEGER,payload TEXT,PRIMARY KEY(id,owner,module,k))");
            sql("CREATE TABLE migrations(source TEXT PRIMARY KEY,checkpoint TEXT)");
            sql("PRAGMA user_version=1");
            sql("COMMIT");
        }
        profile_id = sql("SELECT id FROM profile").at(0).at(0);
        require(valid_id(profile_id), "Invalid profile ID");
        const auto stamp = root/"profile.id";
        if (fs::exists(stamp)) {
            std::string disk;
            std::ifstream(stamp) >> disk;
            require(disk == profile_id, "Profile and database do not match");
        } else {
            std::ofstream out(stamp);
            out << profile_id;
            out.close();
            require(bool(out), "Cannot record profile identity");
        }
        // Additive to schema 1. Older outstanding effects have only their changes.
        sql("CREATE TABLE IF NOT EXISTS effect_scope(id TEXT PRIMARY KEY REFERENCES journal(id),play TEXT NOT NULL,native INTEGER NOT NULL)");
        sql("CREATE INDEX IF NOT EXISTS prepared_effects ON journal(id) WHERE status='prepared'");
        sql("CREATE TABLE IF NOT EXISTS pending_data(id TEXT PRIMARY KEY REFERENCES pending(id) ON DELETE CASCADE,"
            "rows TEXT NOT NULL, size INTEGER NOT NULL DEFAULT 0)");
        sql("CREATE TABLE IF NOT EXISTS legacy_imports(source TEXT PRIMARY KEY,play TEXT NOT NULL UNIQUE)");
    }
    void snapshot(const fs::path& folder, const fs::path& save) {
        fs::create_directories(folder);
        const auto complete = folder/"complete.txt";
        fs::remove(complete);
        {
            Connection target(folder/"save-manager.sqlite3");
            auto* backup = sqlite3_backup_init(target.handle,"main",db.handle,"main");
            require(backup != nullptr,"Cannot start SQLite backup");
            const auto rc = sqlite3_backup_step(backup,-1);
            const auto end = sqlite3_backup_finish(backup);
            require(rc == SQLITE_DONE && end == SQLITE_OK,"Cannot finish SQLite backup");
        }
        const auto owned = root.parent_path()/"player"/"owned.toml";
        const bool has_profile = fs::is_regular_file(owned);
        if (has_profile) fs::copy_file(owned,folder/"owned.toml",fs::copy_options::overwrite_existing);
        else fs::remove(folder/"owned.toml");
        if (!save.empty()) fs::copy_file(save,folder/"terrain.save",fs::copy_options::overwrite_existing);
        else fs::remove(folder/"terrain.save");
        std::ofstream manifest(complete);
        manifest << profile_id << '\n' << save.filename().u8string() << '\n' << has_profile << '\n';
        manifest.close();
        require(bool(manifest),"Incomplete Save Manager backup");
    }
    void backup(const fs::path& save) {
        const auto seq = std::stoull(sql("SELECT max(seq) FROM checkpoints")[0][0]);
        snapshot(root/"backups"/std::to_string(seq % 3),save);
    }
    void before_upgrade(const fs::path& save) {
        const auto dir = root/"migration"/save.filename();
        if (fs::is_regular_file(save) && !fs::exists(dir/"complete.txt")) snapshot(dir,save);
    }
};

// The existing groups and runs formats are retained inside SQLite. A legacy
// registry is read through until its first successful update. Never rewrite it.
inline std::optional<std::string> linked_read(const fs::path& file) {
    const auto profile = file.parent_path().parent_path();
    if (fs::exists(database(profile)) || fs::exists(home(profile)/"profile.id")) {
        Store store(profile);
        auto rows = store.sql("SELECT payload FROM registry WHERE name=?",{file.filename().u8string()});
        if (!rows.empty()) return rows.front().front();
    }
    const auto legacy = profile/"linked-saves"/file.filename();
    if (!fs::exists(legacy)) return {};
    require(fs::file_size(legacy) <= 8*1024*1024, "Legacy registry exceeds size limit");
    std::ifstream stream(legacy,std::ios::binary);
    require(bool(stream),"Cannot read legacy registry");
    return std::string(std::istreambuf_iterator<char>(stream),{});
}
inline void linked_write(const fs::path& file,const std::string& value) {
    Store store(file.parent_path().parent_path());
    store.sql("INSERT OR REPLACE INTO registry VALUES(?,?)",{file.filename().u8string(), value});
}
}
