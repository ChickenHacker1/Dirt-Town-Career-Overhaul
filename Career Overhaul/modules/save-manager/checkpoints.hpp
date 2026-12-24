#pragma once
#include "manager.hpp"
#include <array>

namespace sm {
struct Receipt {
    Id session, checkpoint, run, member;
    std::string file, error;
    fs::path root;
    bool success=false;
    fs::path destination() const {return root/"saves"/fs::u8path(file);}
    fs::path scratch(const char* suffix) const {
        require(valid_id(checkpoint),"Invalid checkpoint staging ID");
        return home(root)/"staging"/(checkpoint+suffix);
    }
};
// A checkpoint made before enrollment can lack a marker but still share
// the same playthrough. Never detach that playthrough or replace its file.
inline bool restricted_file(const fs::path& file,const fs::path& root) {
    const auto tail=checkpoint_tail(file);
    // Also refuse malformed and duplicate markers, which read_marker cannot decode.
    if(tail.find("linked_saves:")!=tail.npos||tail.find("cash_control:2:run:")!=tail.npos) return true;
    const auto prior=identify(tail);
    if(prior.play.empty()) return false;
    if(!fs::exists(database(root))) return true;
    Store db(root);
    return db.profile_id!=prior.profile||
        !db.sql("SELECT 1 FROM plays WHERE id=? AND run!=''",{prior.play}).empty();
}
// Store the exact intended path before Dirt Town replaces its file. Only a
// verified matching checkpoint can complete a pending write after interruption.
inline Receipt prepare(Store& db,const Snapshot& s,const fs::path& file,size_t size) {
    require(s.profile==db.profile_id,"Wrong profile for save");
    auto rows=db.sql("SELECT session,run,member,filename FROM pending WHERE id=? AND play=?",{s.checkpoint,s.play});
    require(rows.size()==1,"Missing or stale checkpoint request");
    const auto& r=rows[0];
    if constexpr(!linking) {
        require(r[1].empty()&&r[2].empty(),unsupported_save);
        if(fs::exists(file)) require(!restricted_file(file,file.parent_path().parent_path()),unsupported_save);
    }
    const auto name=file.filename().u8string();
    require(r[3].empty()||r[3]==name,"Checkpoint destination changed");
    if(db.sql("SELECT 1 FROM plays WHERE id=?",{s.play}).empty()) db.before_upgrade(file);
    const bool replacing=fs::exists(file);
    require(!replacing||fs::is_regular_file(fs::symlink_status(file)),"Invalid checkpoint destination");
    db.sql("BEGIN IMMEDIATE");
    db.sql("UPDATE pending_data SET size=? WHERE id=?",{std::to_string(size),s.checkpoint});
    db.sql("UPDATE pending SET filename=? WHERE id=?",{name,s.checkpoint});
    db.sql("COMMIT");
    return {r[0],s.checkpoint,r[1],r[2],name,{},file.parent_path().parent_path()};
}
inline Snapshot verified_checkpoint(Store& db,const Receipt& event,const fs::path& file) {
    auto staged=db.sql("SELECT rows,size FROM pending_data WHERE id=?",{event.checkpoint});
    if(!staged.empty())
        require(!staged[0][0].empty() && fs::is_regular_file(fs::symlink_status(file)) &&
                fs::file_size(file)==std::stoull(staged[0][1]),"Missing or incomplete checkpoint file");
    auto s=verify_rows(checkpoint_tail(file),staged.empty()?std::string_view{}:staged[0][0]);
    require(s.profile==db.profile_id&&s.checkpoint==event.checkpoint,"Native checkpoint not confirmed");
    return s;
}
inline void discard_scratch(const Receipt& event) {
    std::error_code ec;
    fs::remove(event.scratch(".tmp"),ec);
    fs::remove(event.scratch(".previous"),ec);
}
inline void commit_verified(Store& db,Receipt& event,const Snapshot& s) {
    const auto file=event.destination();
    const auto pending=db.sql("SELECT run,member,map,name FROM pending WHERE id=? AND play=? AND filename=?",
                               {s.checkpoint,s.play,event.file});
    require(pending.size()==1,"Unmatched native completion");
    auto& row=pending.front();
    auto prior=db.sql("SELECT run,member FROM plays WHERE id=?",{s.play});
    require(linking||(row[0].empty()&&(prior.empty()||prior[0][0].empty())),unsupported_save);
    require(prior.empty()||prior[0][0].empty()||(prior[0][0]==row[0]&&prior[0][1]==row[1]),"Conflicting checkpoint ownership");
    if constexpr(linking) if(!row[0].empty()) {
        auto marker=read_marker(file);
        require(marker&&marker->checkpoint==s.checkpoint&&marker->run==row[0]&&marker->member==row[1],
                "Missing or conflicting linked marker");
        Registry registry(event.root);
        if(!registry.commit(*marker,file,fs::u8path(row[2]),row[3])) {
            const auto groups=registry.read();
            const auto& history=groups.at(row[0]).slots.at(row[1]).checkpoints;
            require(std::any_of(history.begin(),history.end(),[&](const auto& cp){
                return cp.id==s.checkpoint&&cp.file==event.file;
            }),"Cannot index linked checkpoint");
        }
    }
    db.sql("BEGIN IMMEDIATE");
    db.sql("INSERT OR IGNORE INTO plays VALUES(?,?,?)",{s.play,row[0],row[1]});
    db.sql("UPDATE plays SET run=?,member=? WHERE id=?",{row[0],row[1],s.play});
    db.sql("INSERT INTO checkpoints SELECT ?,?,?,coalesce(max(seq),0)+1 FROM checkpoints",{s.checkpoint,s.play,event.file});
    require(!db.sql("SELECT 1 FROM checkpoints WHERE id=? AND play=? AND file=?",
                    {s.checkpoint,s.play,event.file}).empty(),"Checkpoint index update failed");
    db.sql("DELETE FROM pending WHERE id=?",{s.checkpoint});
    db.sql("INSERT OR IGNORE INTO migrations VALUES(?,?)",{event.file,s.checkpoint});
    db.sql("COMMIT");
    event.success=true;
    discard_scratch(event);
    try {db.backup(file);}
    catch(...) {event.error="Checkpoint saved. Save Manager could not update the rotating backup.";}
}
inline void confirm(Store& db,Receipt& event) {
    commit_verified(db,event,verified_checkpoint(db,event,event.destination()));
}
inline void verify_native_bytes(const fs::path& file,std::string_view bytes) {
    std::ifstream input(file,std::ios::binary);
    std::array<char,65536> buffer;
    while(!bytes.empty()) {
        const auto n=std::min(buffer.size(),bytes.size());
        require(input.read(buffer.data(),n)&&bytes.substr(0,n)==std::string_view(buffer.data(),n),
                "Dirt Town wrote an incomplete or changed checkpoint.");
        bytes.remove_prefix(n);
    }
    require(input.peek()==std::char_traits<char>::eof()&&!input.bad(),"Unexpected checkpoint length.");
}
inline void undo_publish(const Receipt& event,bool replacing) {
    const auto file=event.destination();
    if(replacing) {
        require(MoveFileExW(event.scratch(".previous").c_str(),file.c_str(),
                            MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0,
                "Unable to restore the previous checkpoint. Keep the Save Manager staging folder for recovery.");
    } else if(fs::exists(file)) {
        require(MoveFileExW(file.c_str(),event.scratch(".tmp").c_str(),MOVEFILE_WRITE_THROUGH)!=0,
                "Unable to withdraw the unconfirmed checkpoint. Check Save Manager recovery.");
    }
}
template<class WriteFile>
inline void publish(Store& db,Receipt& event,std::string_view bytes,WriteFile write_file) {
    const auto file=event.destination(),temp=event.scratch(".tmp"),previous=event.scratch(".previous");
    const bool replacing=fs::exists(file);
    fs::create_directories(temp.parent_path());
    require(!fs::exists(temp)&&!fs::exists(previous),"An earlier checkpoint attempt still needs recovery.");
    bool published=false;
    try {
        auto staged=db.sql("SELECT rows FROM pending_data WHERE id=?",{event.checkpoint});
        require(!staged.empty()&&!staged.front()[0].empty(),"Missing staged checkpoint data.");
        verify_rows(bytes,staged.front()[0]);
        require(write_file(temp),"Dirt Town did not write this checkpoint.");
        verify_native_bytes(temp,bytes);
        if(replacing)
            require(ReplaceFileW(file.c_str(),temp.c_str(),previous.c_str(),0,nullptr,nullptr)!=0,
                    "Could not replace the previous checkpoint.");
        else
            require(MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_WRITE_THROUGH)!=0,
                    "Could not install the new checkpoint.");
        published=true;
        confirm(db,event);
    } catch(...) {
        if(event.success) throw;
        if(published||fs::exists(previous)) undo_publish(event,replacing);
        discard_scratch(event);
        db.cancel_checkpoint(event.checkpoint);
        throw;
    }
}
inline void recover_files(const fs::path& root) {
    if(!fs::exists(database(root))) return;
    Store db(root);
    for(auto& row:db.sql("SELECT session,id,run,member,filename FROM pending WHERE filename!='' ORDER BY rowid")) {
        if(!linking&&!row[2].empty()) continue;
        auto path=fs::u8path(row[4]);
        require(path==path.filename()&&path.extension()==L".save","Invalid staged save filename");
        Receipt event{row[0],row[1],row[2],row[3],row[4],{},root};
        const auto previous=event.scratch(".previous");
        const bool retained=fs::is_regular_file(fs::symlink_status(previous));
        if(!retained && fs::exists(event.scratch(".tmp"))) {
            // The process stopped before publication. Never install a partial file.
            discard_scratch(event);
            db.cancel_checkpoint(event.checkpoint);
            continue;
        }
        bool verified=false;
        try {
            const auto identity=disk_identity(event.destination());
            if(!identity.checkpoint.empty() && identity.checkpoint!=event.checkpoint) continue;
            if(identity.checkpoint.empty()&&!retained) continue;
            // Without a retained copy, leave a damaged file unindexed for
            // manual recovery. It must not block unrelated careers.
            const auto snapshot=verified_checkpoint(db,event,event.destination());
            verified=true;
            commit_verified(db,event,snapshot);
        } catch(...) {
            if(event.success) throw;
            if(!retained) {
                if(verified) throw;
                continue;
            }
            undo_publish(event,true);
            discard_scratch(event);
            db.cancel_checkpoint(event.checkpoint);
        }
    }
}
}
