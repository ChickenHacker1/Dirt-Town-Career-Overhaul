#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <iostream>
#include "../checkpoints.hpp"

namespace {
using namespace sm;
std::string job="offered";
int effect_calls=0;
int32_t receipt=SM_RECOVERY;
int32_t apply(const char*,int32_t check,void*) {
    if(!check) ++effect_calls;
    return receipt;
}
int32_t collect_job(const SMContext*,SMVisitor emit,void* sink,void*) {
    const SMRecord r{"missions","job",SM_CHECKPOINT,1,0,job.data(),static_cast<uint32_t>(job.size())};
    return emit(&r,sink);
}
int32_t restore_job(const SMRecord* r,void*) {
    job.assign(static_cast<const char*>(r->bytes),r->length);
    return SM_OK;
}
SMRecord amount(const char* mod,const char* key,int64_t& value,unsigned rev=0,uint32_t scope=SM_PLAYTHROUGH) {
    return {mod,key,scope,1,rev,&value,sizeof(value)};
}
int64_t get(const char* mod,const char* key,uint32_t scope=SM_PLAYTHROUGH) {
    int64_t result=-1;
    auto status=api.read(mod,scope,key,[](const SMRecord* r,void* user)->int32_t {
        assert(r->length==sizeof(int64_t));
        std::memcpy(user,r->bytes,r->length);return SM_OK;
    },&result);
    assert(status==SM_OK||status==SM_MISSING||status==SM_UNAVAILABLE);
    return result;
}
int transact(const Id& id,std::vector<SMRecord> values,const char* effect=nullptr) {
    SMTransaction tx{sizeof(SMTransaction),ctx.session,id.c_str(),effect,values.data(),static_cast<uint32_t>(values.size())};
    return api.commit(&tx);
}
Snapshot checkpoint(const fs::path& file,bool crash=false) {
    Store db(profile);
    auto next=stage(db,ctx.run,ctx.member,{},{});
    const auto& rows=next.rows;
    std::string data="DIGSAVEG";
    Decoder decoder;
    for(auto& s:rows) {
        assert(s.size()<128&&decoder.take(s));
        data+=static_cast<char>(s.size());data+=s;
    }
    auto result=decoder.finish();
    auto event=prepare(db,identify(data),file,data.size());
    std::ofstream(file,std::ios::binary).write(data.data(),data.size());
    if(!crash) {confirm(db,event);assert(event.success);}
    return result;
}
}
int main() {
    using namespace sm;
    const auto root=fs::absolute("build/storage-fixtures")/new_id();
    fs::create_directories(root/"saves");
    fs::create_directories(root/"player");
    std::ofstream(root/"player"/"owned.toml")<<"credits = 10000";
    {
        Snapshot big{new_id(),new_id(),new_id(),{}};
        std::string binary(provider_limit-1,'\0');
        for(size_t i=0;i<binary.size();++i) binary[i]=static_cast<char>(i);
        for(int i=0;i<4;++i) {
            const auto name="p"+std::to_string(i);
            big.records[{name,"x"}]={name,"x",1,binary};
        }
        // Each pN:x:1:<payload>: adds eight metadata bytes.
        const auto extra=(compact_limit-4*(base64_size(binary.size())+8)-8)/4*3;
        big.records[{"p4","x"}]={"p4","x",1,binary.substr(0,extra)};
        auto rows=big.encode();
        assert(rows.size()==chunk_count(compact_limit)+1 && rows.back().substr(0,10)=="sm_save:2:");
        const auto packed=pack_rows(rows);
        const auto file=root/"saves"/"max-size.save";
        std::ofstream(file,std::ios::binary)<<"DIGSAVEG"<<packed<<std::string(600000,'\0');
        const auto decoded=verify_rows(checkpoint_tail(file),packed);
        for(const auto& [key,item]:big.records) assert(decoded.records.at(key).value==item.value);
        const auto rejects=[](const auto& input) {
            try { Decoder d;for(const auto& row:input) d.take(row);d.finish(); }
            catch(...) {return true;}
            return false;
        };
        rows.front()[8]='1';
        assert(rejects(rows));
        rows.front()[8]='2';
        rows.front().back()^=1;
        assert(rejects(rows));
        rows.front().back()^=1;
        rows.insert(rows.end()-1,"sm_data:2:"+std::to_string(chunk_count(compact_limit))+":A");
        assert(rejects(rows));
        big.records.erase({"p4","x"});
        big.records[{"p4","xy"}]={"p4","xy",1,binary.substr(0,extra)};
        bool blocked=false;
        try {big.encode();} catch(const CapacityError& error) {
            blocked=std::string(error.what()).find("786433")!=std::string::npos;
        }
        assert(blocked);
        Snapshot old_format{new_id(),new_id(),new_id(),{}};
        old_format.records[{"p0","x"}]={"p0","x",1,binary.substr(0,(hex_limit-8)/2)};
        assert(old_format.encode().back()[8]=='1');
        old_format.records.begin()->second.value.push_back('z');
        assert(old_format.encode().back()[8]=='2');
        std::cout<<"Legacy format boundary, compact 768 KiB, binary reload, corruption and overflow passed.\n";
    }
    // Identical files share an import only within one profile. Include binary
    // data beyond the first read buffer and verify the final byte matters.
    const auto source_file=root/"saves"/"original.save";
    std::ofstream(source_file,std::ios::binary)<<"DIGSAVEG"<<std::string(131072,'\0')<<"A";
    const auto open_source=[](const fs::path& profile_root,const LegacySource& source) {
        start(profile_root);
        resumed=true;
        resolve(SM_SOLO,{},{},{},nullptr,source);
        const Id play=ctx.playthrough;
        close();
        return play;
    };
    const auto original_source=LegacySource::select(source_file);
    const auto imported_play=open_source(root,original_source);
    assert(valid_id(imported_play)&&open_source(root,original_source)==imported_play);
    const auto sibling=root/"sibling";
    fs::create_directories(sibling/"saves");
    const auto other_file=sibling/"saves"/"copy.save";
    fs::copy_file(source_file,other_file);
    assert(open_source(sibling,LegacySource::select(other_file))!=imported_play);
    std::ofstream(source_file,std::ios::binary)<<"DIGSAVEG"<<std::string(131072,'\0')<<"B";
    assert(open_source(root,LegacySource::select(source_file))!=imported_play);
    const auto stale=LegacySource::select(source_file);
    std::ofstream(source_file,std::ios::binary|std::ios::app)<<"changed";
    for(const auto& bad_source:{LegacySource{},stale,LegacySource::select(other_file)}) {
        bool refused=false;
        try {open_source(root,bad_source);} catch(...) {refused=true;}
        assert(refused&&!ctx.ready);
        close();
    }
    start(root);resumed=true;resolve(SM_GUEST);
    assert(ctx.ready&&!*ctx.playthrough);
    close();
    assert(Store(root).sql("SELECT play FROM legacy_imports").size()==2);
    std::cout<<"Legacy fingerprints, independent profiles, changed sources and guest isolation passed.\n";
    Snapshot parcels;
    import_land(parcels,{"land_ownership:title2:stale","land_ownership:resale1:old","land_ownership:fine1:old",
                         "land_ownership:1:10:1+,","land_job_sites:repair1:10:stuff"});
    assert(parcels.records.size()==1);
    assert(parcels.records.at({"land_ownership","parcels"}).value=="land_ownership:1:10:1+,\nland_job_sites:repair1:10:stuff\n");
    bool duplicate=false;
    try {import_land(parcels,{"land_ownership:1:10:1-,"});} catch(...) {duplicate=true;}
    assert(duplicate);
    Snapshot legacy;
    import_missions(legacy,{"dynamic_missions:2:decisions","dynamic_missions:2:10:accepted"});
    legacy.profile=new_id();legacy.play=new_id();legacy.checkpoint=new_id();
    Decoder absent;
    for(auto& line:legacy.encode()) absent.take(line);
    auto copy=absent.finish();
    import_missions(copy,{"dynamic_missions:1:elsewhere:20:accepted"});
    const auto& preserved=copy.records.at({"dynamic_missions","state"});
    assert(preserved.version==1 && preserved.value=="dynamic_missions:2:decisions\ndynamic_missions:2:10:accepted\n");
    for(auto row:{"dynamic_missions:2:decisions","dynamic_missions:3:decisions"}) {
        bool refused=false;
        try {import_missions(copy,{row});} catch(...) {refused=true;}
        assert(refused);
    }
    SMProvider p{sizeof(SMProvider),1,"cash","1",1,15,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,apply};
    assert(api.register_provider(&p)==SM_OK && api.register_provider(&p)==SM_CONFLICT);
    p.api_version=2;assert(api.register_provider(&p)==SM_INVALID);p.api_version=1;
    p.effect=nullptr;
    for(auto name:{"fleet","land"}) {p.module_id=name;assert(api.register_provider(&p)==SM_OK);}
    p.module_id="missions";p.collect=collect_job;p.restore=restore_job;
    assert(api.register_provider(&p)==SM_OK);
    start(root); resolve(SM_SOLO);
    assert(api.register_provider(&p)==SM_BUSY);
    int64_t balance=1000000,yes=1,no=0;
    assert(transact(new_id(),{amount("cash","wallet",balance)})==SM_OK);
    const auto save=root/"saves"/"Quarry.save";
    std::ofstream(save)<<"old file";
    job=std::string(200,'a')+std::string("\0b",2);
    const auto a=checkpoint(save);
    assert(fs::exists(home(root)/"migration"/"Quarry.save"/"terrain.save"));
    const auto purchase=new_id();
    balance=800000;
    auto buy=std::vector<SMRecord>{amount("cash","wallet",balance,1),amount("fleet","dozer",yes)};
    assert(transact(purchase,buy)==SM_OK);
    assert(transact(purchase,buy)==SM_ALREADY_COMMITTED);
    assert(transact(new_id(),buy)==SM_CONFLICT);
    balance=500000;
    assert(transact(purchase,buy)==SM_CONFLICT);
    assert(transact(new_id(),{amount("cash","wallet",balance,2),amount("land","parcel",yes)})==SM_OK);
    job="complete";
    auto b=checkpoint(root/"saves"/"Quarry.2.save",true);
    assert(b.play==a.play&&a.checkpoint!=b.checkpoint);
    close();recover_files(root);recover_files(root);
    assert(Store(root).sql("SELECT id FROM checkpoints").size()==2);
    start(root);live=a;resolve(SM_SOLO);
    assert(job.size()==202&&get("cash","wallet")==500000&&get("fleet","dozer")==1&&get("land","parcel")==1);
    auto disabled=providers.extract("missions");
    close();start(root);live=b;resolve(SM_SOLO);
    auto c=checkpoint(root/"saves"/"Quarry.3.save");
    assert(c.records.at({"missions","job"}).value=="complete");
    providers.insert(std::move(disabled));
    auto tx=new_id();
    balance=650000;
    std::vector<SMRecord> sell{amount("fleet","dozer",no,1),amount("cash","wallet",balance,3)};
    assert(transact(tx,sell,"cash")==SM_RECOVERY&&!ctx.ready);
    assert(api.recover()==SM_RECOVERY&&effect_calls==1);
    receipt=SM_OK;
    close();start(root);live=a;resolve(SM_SOLO);
    assert(get("cash","wallet")==650000&&get("fleet","dozer")==0);
    assert(transact(tx,sell,"cash")==SM_ALREADY_COMMITTED&&effect_calls==1);
    receipt=SM_MISSING;
    assert(transact(new_id(),{amount("land","parcel",no,1)},"cash")==SM_IO_ERROR&&get("land","parcel")==1);
    const Id group=new_id(),run=new_id();
    if constexpr(linking) {
        close();start(root);resolve(SM_SOLO,group,run,new_id());
        assert(get("cash","wallet")==-1);
        assert(transact(new_id(),{amount("cash","company",balance,0,SM_RUN)})==SM_OK);
        close();start(root);resolve(SM_SOLO,group,run,new_id());
        assert(get("cash","company",SM_RUN)==650000);
    } else {
        close();start(root);
        bool refused=false;
        try { resolve(SM_SOLO,group,run,new_id()); } catch(...) { refused=true; }
        assert(refused&&!ctx.ready);
        Store prior(root);
        const auto member=new_id();
        prior.sql("UPDATE plays SET run=?,member=? WHERE id=?",{run,member,a.play});
        assert(restricted_file(save,root));
        close();start(root);live=a;
        refused=false;
        try { resolve(SM_SOLO); } catch(...) { refused=true; }
        assert(refused&&!ctx.ready);
        close();start(root);resolve(SM_SOLO);
        refused=false;
        try { checkpoint(save); } catch(...) { refused=true; }
        assert(refused&&disk_identity(save).checkpoint==a.checkpoint);
        assert(prior.sql("SELECT run FROM plays WHERE id=?",{a.play})[0][0]==run);
        prior.sql("UPDATE plays SET run='',member='' WHERE id=?",{a.play});
        close();start(root);resolve(SM_SOLO);
        assert(transact(new_id(),{amount("cash","company",balance,0,SM_RUN)})==SM_INVALID);
    }
    close(); start(root);live=a;resolve(SM_HOST);
    assert(get("cash","wallet")==650000&&get("cash","company",SM_RUN)==-1);
    close(); start(root/"peer");live=a;resolve(SM_GUEST);
    assert(!*ctx.playthrough&&live.records.empty()&&get("cash","wallet")==-1);
    assert(transact(new_id(),{amount("cash","wallet",balance)})==SM_INVALID);
    assert(transact(new_id(),{amount("cash","personal",balance,0,SM_PROFILE)})==SM_OK);
    close();start(root/"peer");resolve(SM_GUEST);
    assert(get("cash","personal",SM_PROFILE)==balance);
    close();start(root);live=a;
    bool rejected=false;
    try {resolve(SM_HOST,group,run,new_id());} catch(...) {rejected=true;}
    assert(rejected&&api.recover()==SM_UNAVAILABLE);
    Decoder bad;auto rows=a.encode();rows[0].back()='z';
    rejected=false;
    try {for(auto& r:rows)bad.take(r);bad.finish();}catch(...){rejected=true;}
    assert(rejected);
    // A failed transaction check must not reapply an old mission snapshot in a live session.
    close();start(root);live=a;resolve(SM_SOLO);job="in progress";
    receipt=SM_RECOVERY;
    assert(transact(new_id(),{amount("land","parcel",no,1)},"cash")==SM_RECOVERY);
    receipt=SM_MISSING;
    assert(api.recover()==SM_OK&&job=="in progress"&&get("land","parcel")==1);
    // One uncertain trade reserves both profile records and its originating
    // career, even when the caller supplied no playthrough record.
    receipt=SM_RECOVERY;
    const auto uncertain=new_id();
    assert(transact(uncertain,{amount("fleet","personal",yes,0,SM_PROFILE),
        amount("cash","imported",balance,0,SM_PROFILE)},"cash")==SM_RECOVERY);
    const int calls=effect_calls;
    close();start(root);live=b;
    rejected=false;
    try {resolve(SM_SOLO);} catch(...) {rejected=true;}
    assert(rejected&&!ctx.ready&&effect_calls==calls);
    close();start(root);resolve(SM_SOLO);
    assert(transact(new_id(),{amount("cash","other",balance,0,SM_PROFILE),
                              amount("fleet","isolated",yes)})==SM_OK);
    auto independent=checkpoint(root/"saves"/"independent.save");
    assert(transact(new_id(),{amount("fleet","personal",no,0,SM_PROFILE),
                              amount("land","new",yes)},"cash")==SM_RECOVERY);
    assert(!ctx.ready&&effect_calls==calls);
    close();start(root);live=independent;resolve(SM_HOST);
    assert(get("cash","other",SM_PROFILE)==balance&&get("land","new")==-1);
    auto never=[](const SMRecord*,void*)->int32_t{assert(false);return SM_OK;};
    assert(api.read("cash",SM_PROFILE,"imported",never,nullptr)==SM_RECOVERY&&!ctx.ready);
    close();start(root);resolve(SM_GUEST);
    assert(api.read("fleet",SM_PROFILE,"personal",never,nullptr)==SM_RECOVERY&&!ctx.ready);
    close();start(root);live=a;receipt=SM_MISSING;resolve(SM_SOLO);
    assert(get("fleet","personal",SM_PROFILE)==-1&&effect_calls==calls);
    assert(Store(root).sql("SELECT id FROM effect_scope").empty());
    // Stop after replacement, before indexing. The original is still in staging.
    const auto damaged=root/"saves"/"recover.save";
    const auto good=checkpoint(damaged);
    const auto original=checkpoint_tail(damaged);
    for(bool retained:{true,false}) {
        const auto interrupted=checkpoint(damaged,true);
        Receipt event{ctx.session,interrupted.checkpoint,{},{},"recover.save",{},root};
        if(retained) {
            fs::create_directories(event.scratch(".previous").parent_path());
            std::ofstream(event.scratch(".previous"),std::ios::binary)<<original;
        } else {
            // Simulate a pre-0.1.8 pending save with no staged copy.
            Store(root).sql("DELETE FROM pending_data WHERE id=?",{interrupted.checkpoint});
        }
        auto corrupt=checkpoint_tail(damaged);
        auto pos=corrupt.find("sm_data:");
        assert(pos!=corrupt.npos);
        corrupt[pos+static_cast<unsigned char>(corrupt[pos-1])-1]^=1;
        std::ofstream(damaged,std::ios::binary)<<corrupt;
        recover_files(root);
        recover_files(root);
        assert(Store(root).sql("SELECT id FROM checkpoints WHERE id=?",{interrupted.checkpoint}).empty());
        assert(checkpoint_tail(damaged)==(retained?original:corrupt));
        if(retained) {
            assert(verify_rows(checkpoint_tail(damaged),good.packed()).checkpoint==good.checkpoint);
            assert(!fs::exists(event.scratch(".previous")));
        }
    }
    std::cout<<"Interrupted replacement restored and damaged legacy pending save left unindexed.\n";
    std::cout<<"Shared inventory, independent profile keys, origin, failed batch and confirmed rollback passed.\n";
    for(int i=0;i<3;++i) assert(fs::exists(home(root)/"backups"/std::to_string(i)/"complete.txt"));
    std::cout<<"Checkpoint rollback, binary records, missing providers, receipts, recovery, profiles, hosts and guests passed.\n";
}
