#pragma once
#include "records.hpp"
#include <bcrypt.h>
#include <array>
#pragma comment(lib,"bcrypt.lib")

namespace sm {
// A legacy checkpoint has no playthrough ID. Bind the file selected in the
// register to this launch, then fingerprint it only if the decoder found no ID.
struct LegacySource {
    fs::path file;
    uintmax_t size{};
    fs::file_time_type modified{};

    static LegacySource select(const fs::path& path) {
        return {path,fs::file_size(path),fs::last_write_time(path)};
    }
    void verify(const fs::path& root) const {
        require(!file.empty() && !_wcsicmp(file.parent_path().c_str(),(root/"saves").c_str()) &&
                fs::is_regular_file(fs::symlink_status(file)) && fs::file_size(file)==size &&
                fs::last_write_time(file)==modified,
                "Cannot verify the original save. Select it again in the Site Register.");
    }
    std::string fingerprint(const fs::path& root) const {
        verify(root);
        std::ifstream input(file,std::ios::binary);
        char header[8];
        require(input.read(header,sizeof header) && std::string_view(header,8)=="DIGSAVEG",
                "Cannot read the original save.");
        input.seekg(0);
        BCRYPT_HASH_HANDLE hash=nullptr;
        require(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE,&hash,nullptr,0,nullptr,0,0)>=0,
                "Cannot identify the original save.");
        struct Release { BCRYPT_HASH_HANDLE hash; ~Release(){BCryptDestroyHash(hash);} } release{hash};
        std::array<unsigned char,65536> buffer;
        for(auto remaining=size;remaining;) {
            const auto n=static_cast<ULONG>(std::min<uintmax_t>(buffer.size(),remaining));
            require(input.read(reinterpret_cast<char*>(buffer.data()),n) &&
                    BCryptHashData(hash,buffer.data(),n,0)>=0,"Cannot read the complete original save.");
            remaining-=n;
        }
        unsigned char digest[32];
        require(BCryptFinishHash(hash,digest,sizeof digest,0)>=0,"Cannot identify the original save.");
        verify(root);
        return hex({reinterpret_cast<const char*>(digest),sizeof digest});
    }
};

inline Id import_playthrough(Store& db,const fs::path& root,const LegacySource& source) {
    const auto digest=source.fingerprint(root);
    // Commit before the wallet opens. A payment can precede the first managed
    // save, and a failed or interrupted conversion must use this ID on retry.
    db.sql("BEGIN IMMEDIATE");
    db.sql("INSERT OR IGNORE INTO legacy_imports(source,play) VALUES(?,?)",{digest,new_id()});
    const auto rows=db.sql("SELECT play FROM legacy_imports WHERE source=?",{digest});
    require(rows.size()==1 && valid_id(rows[0][0]),"Cannot verify the imported career.");
    db.sql("COMMIT");
    return rows[0][0];
}
}
