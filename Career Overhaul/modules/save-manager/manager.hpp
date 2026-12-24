#pragma once
#include "records.hpp"
#include "legacy_import.hpp"
#include "../framework/release_features.hpp"
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>

namespace sm {
inline constexpr bool linking=framework::release_features::linked_maps;
inline constexpr char unsupported_save[]="This save requires a different build. Choose another save.";
struct Provider : SMProvider {
    decltype(SMProviderWithSite::prepare_site) prepare_site=nullptr;
};
inline std::map<std::string,Provider> providers;
inline const SMWallet* wallet=nullptr;
// Before the first managed payment the native profile supplies the balance.
// Once a trade commits, the profile ledger is authoritative across all sites.
struct GlobalCredits {
    const double* slot=nullptr;
    uint64_t revision=0;
    double persisted=0;
};
inline GlobalCredits global;
inline std::atomic<DWORD> game_thread{};
inline bool busy=false;
inline SMContext ctx{};
inline uintptr_t active_site{};
inline bool resumed{};
inline Snapshot live;
inline fs::path profile;
inline std::string reason;
inline bool restored=false, identity_valid=false;
using Target=std::tuple<std::string,std::string,std::string>;
inline std::set<Target> shared_accounts;
inline bool native_account=false, opening_wallet=false;
inline uint32_t cash_scope=SM_PROFILE;
inline bool on_thread() { return game_thread==GetCurrentThreadId(); }
struct Guard {
    bool previous;
    Guard():previous(std::exchange(busy,true)) {}
    ~Guard(){busy=previous;}
};
inline void set_id(char (&out)[33],const std::string& id) {
    require(id.empty()||valid_id(id),"Invalid Save Manager ID");
    strcpy_s(out,id.c_str());
}
inline void notify(uint32_t event,const char* op="") {
    Guard guard;
    for(const auto& [id,p]:providers)
        if(p.observe) try { p.observe(event,&ctx,op,p.user); } catch(...) {}
}
inline void stop(const char* message) {
    ctx.ready=0;
    reason=message;
    notify(SM_RECOVERY_REQUIRED);
}
inline std::string site_error(const std::string& module,const char* detail) {
    const std::string label=module=="land_ownership"?"Land Ownership":module;
    return label+" blocked this site. "+detail+" Payments and saving are paused. Reopen after recovery.";
}
inline int32_t fail_site(const char* session,const char* module,const char* detail) try {
    if(!on_thread()||!identity_valid||!ctx.session[0]||!session||strcmp(session,ctx.session)) return SM_UNAVAILABLE;
    if(!module||!providers.count(module)||!detail||!*detail) return SM_INVALID;
    const auto message=site_error(module,detail);
    identity_valid=false; // Receipt recovery cannot repair provider state.
    if(ctx.ready) stop(message.c_str());
    else if(reason.empty()) reason=message; // The opening hook reports this once.
    else reason=message+" "+reason;
    return SM_OK;
} catch(...) {return SM_IO_ERROR;}
inline void start(const fs::path& root) {
    game_thread=GetCurrentThreadId();
    profile=root;
    active_site=0; resumed=false;
    ctx={}; ctx.size=sizeof ctx;
    set_id(ctx.session,new_id());
    live={};
    restored=identity_valid=false;
    shared_accounts.clear();
    native_account=!wallet;
    cash_scope=SM_PROFILE;
    global={};
    reason.clear();
    notify(SM_LAUNCH_REQUESTED);
}
inline void close() {
    notify(SM_SESSION_CLOSED);
    global={};
    active_site=0; resumed=false;
    ctx={}; live={}; profile.clear(); reason.clear();
}
inline int32_t register_provider(const SMProvider* p) try {
    if(busy||ctx.session[0]||(game_thread&&!on_thread())) return SM_BUSY;
    if(!p||p->size<sizeof(SMProvider)||p->api_version!=1||!p->module_id||!token(p->module_id)||
       !strcmp(p->module_id,"save_manager")||!p->module_version||!p->data_version||!p->scope_mask||p->scope_mask>15) return SM_INVALID;
    Provider provider{*p};
    if(p->size>=sizeof(SMProviderWithSite)) {
        provider.prepare_site=reinterpret_cast<const SMProviderWithSite*>(p)->prepare_site;
        if(!provider.prepare_site) return SM_INVALID;
    }
    return providers.emplace(p->module_id,provider).second ? SM_OK : SM_CONFLICT;
} catch(...) { return SM_IO_ERROR; }
inline int32_t context(SMContext* out) {
    if(!out||out->size<sizeof(SMContext)) return SM_INVALID;
    if(!on_thread()||!ctx.session[0]) return SM_UNAVAILABLE;
    *out=ctx;
    return SM_OK;
}
inline std::string owner(uint32_t scope) {
    if(scope==SM_PROFILE && ctx.profile[0]) return std::string("profile/")+ctx.profile;
    if constexpr(linking) if(scope==SM_RUN && ctx.role==SM_SOLO && ctx.run[0]) return std::string("run/")+ctx.run;
    if(scope==SM_PLAYTHROUGH && ctx.role!=SM_GUEST && ctx.playthrough[0]) return std::string("play/")+ctx.playthrough;
    return {};
}
inline bool valid(const SMRecord& r,const SMProvider& p) {
    return r.scope<=SM_PROFILE && (p.scope_mask & (1u<<r.scope)) && r.version==p.data_version &&
        r.length<=provider_limit && (!r.length||r.bytes) && r.key && token(r.key) &&
        (!p.validate||p.validate(&r,p.user)==SM_OK);
}
struct Sink {
    const std::string& module;
    const SMProvider& provider;
    Records& records;
    bool failed=false;
    size_t bytes=0;
};
inline int32_t emit_record(const SMRecord* r,void* dest) {
    auto& s=*static_cast<Sink*>(dest);
    try {
        if(r&&r->module_id&&s.module==r->module_id&&r->scope==SM_CHECKPOINT&&valid(*r,s.provider)&&
           (s.bytes+=r->length+1)<=provider_limit) {
            Record item{s.module,r->key,r->version,r->length?std::string(static_cast<const char*>(r->bytes),r->length):""};
            if(s.records.emplace(std::make_pair(s.module,item.key),item).second) return SM_OK;
        }
    } catch(...) {}
    s.failed=true;
    return SM_INVALID;
}
struct PendingEffect {
    std::string id,effect,play;
    bool native=false,disabled=false;
    std::vector<Target> targets;
};
inline bool payment_provider(std::string_view id) {
    return id=="dynamic_missions"||id=="paid_vehicles"||id=="land_ownership";
}
// A profile can have independent imported balances and a shared fleet, all
// under the same owner. Match the complete record identity for those assets.
inline std::vector<PendingEffect> pending_effects(Store& db) {
    std::vector<PendingEffect> result;
    for(const auto& row:db.sql("SELECT j.id,j.effect,s.play,s.native FROM journal j "
            "LEFT JOIN effect_scope s ON s.id=j.id WHERE j.status='prepared'")) {
        PendingEffect op{row[0],row[1],row[2],row[3]=="1",false,{}};
        // Before 0.1.7 a native (including guest) payment had no wallet row.
        bool legacy_native=row[3].empty()&&payment_provider(op.effect);
        for(const auto& r:db.sql("SELECT owner,module,k FROM changes WHERE id=?",{op.id})) {
            if(r[0].compare(0,5,"play/")==0 && op.play.empty()) op.play=r[0].substr(5);
            if(!linking && r[0].compare(0,4,"run/")==0) op.disabled=true;
            if(r[1]=="cash_control") legacy_native=false;
            op.targets.emplace_back(r[0],r[1],r[2]);
        }
        require(!op.targets.empty(),"Missing transaction reservations. Restore the matching backup.");
        op.native|=legacy_native;
        result.push_back(std::move(op));
    }
    return result;
}
inline bool affects(const PendingEffect& op,const std::set<Target>& writes={}) {
    if(!op.play.empty()&&op.play==ctx.playthrough) return true;
    if(op.native&&native_account) return true;
    for(const auto& t:op.targets)
        if(shared_accounts.count(t)||writes.count(t)||
           (ctx.run[0]&&std::get<0>(t)==owner(SM_RUN))) return true;
    return false;
}
inline std::string recovery_message(Store& db,const std::string& play) {
    auto files=db.sql("SELECT file FROM checkpoints WHERE play=? ORDER BY seq DESC LIMIT 1",{play});
    const auto label=!files.empty()?files.front()[0]:play.empty()?std::string("shared profile"):play;
    return "Unconfirmed transaction for "+label+". Open an independent career or check Save Manager recovery.";
}
inline void check_access(Store& db,const std::set<Target>& writes={}) {
    for(const auto& op:pending_effects(db)) if(affects(op,writes))
        throw std::runtime_error(recovery_message(db,op.play));
}
inline std::string credit_bytes(double amount) {
    require(std::isfinite(amount),"Invalid global credit balance.");
    return hex({reinterpret_cast<const char*>(&amount),sizeof(amount)});
}
inline void open_global(double& credits) {
    Store db(profile);
    check_access(db);
    auto rows=db.sql("SELECT version,revision,payload FROM records WHERE owner=? AND module='save_manager' AND k='global_credits'",
                     {owner(SM_PROFILE)});
    if(rows.empty()) return;
    const auto& row=rows.front();
    const auto bytes=unhex(row[2]);
    const auto revision=std::stoull(row[1]);
    require(row[0]=="1"&&revision&&revision<INT64_MAX&&std::to_string(revision)==row[1]&&bytes.size()==sizeof(double),
            "Invalid global credit record. Restore the matching profile backup.");
    std::memcpy(&credits,bytes.data(),sizeof(credits));
    require(std::isfinite(credits),"Invalid saved global balance.");
    global.persisted=credits;
    global.revision=revision;
}
inline bool flush_wallet() try {
    if(wallet&&wallet->flush()!=SM_OK) return false;
    if(!native_account||!global.revision) return true;
    if(!global.slot||!ctx.ready||busy||global.revision>=INT64_MAX) return false;
    const auto amount=*global.slot;
    if(amount==global.persisted) return true;
    // Ordinary gameplay can change credits outside a provider transaction.
    // Never overwrite a newer balance or an outstanding payment reservation.
    Guard guard;
    Store db(profile);
    db.sql("BEGIN IMMEDIATE");
    check_access(db);
    db.sql("UPDATE records SET payload=?,revision=revision+1 WHERE owner=? AND module='save_manager' "
           "AND k='global_credits' AND version=1 AND revision=? AND payload=?",
           {credit_bytes(amount),owner(SM_PROFILE),std::to_string(global.revision),credit_bytes(global.persisted)});
    require(db.sql("SELECT changes()")[0][0]=="1","Global balance changed. Reopen the site.");
    db.sql("COMMIT");
    ++global.revision;
    global.persisted=amount;
    return true;
} catch(const std::exception& e) {
    identity_valid=false;
    stop(e.what());
    return false;
}
inline int32_t read(const char* module,uint32_t scope,const char* key,SMVisitor visit,void* user) try {
    if(!on_thread()||!identity_valid||(!ctx.ready&&!busy)) return SM_UNAVAILABLE;
    if(!module||!key||!token(module)||!token(key)||!visit||!providers.count(module)||
       scope>SM_PROFILE||!(providers.at(module).scope_mask&(1u<<scope))) return SM_INVALID;
    Guard guard;
    if(scope==SM_CHECKPOINT) {
        if(ctx.role==SM_GUEST) return SM_UNAVAILABLE;
        const auto item=live.records.find({module,key});
        if(item==live.records.end()) return SM_MISSING;
        const auto r=item->second.view();
        return visit(&r,user);
    }
    auto account=owner(scope);
    if(account.empty()) return SM_UNAVAILABLE;
    Store db(profile);
    if(opening_wallet&&!strcmp(module,"cash_control")) {
        native_account=false;
        cash_scope=scope; // Includes the missing record that a new wallet will seed.
    }
    if(scope==SM_PROFILE) {
        db.sql("BEGIN");
        shared_accounts.emplace(account,module,key);
        try {check_access(db);}
        catch(const std::exception& e) {
            identity_valid=false; // A provider could not load its account. Require a fresh launch.
            stop(e.what());
            return SM_RECOVERY;
        }
    }
    auto result=db.sql("SELECT version,revision,payload FROM records WHERE owner=? AND module=? AND k=?",
                                    {account,module,key});
    if(scope==SM_PROFILE) db.sql("COMMIT");
    if(result.empty()) return SM_MISSING;
    auto& row=result.front();
    Record value{module,key,number(row[0]),unhex(row[2])};
    auto r=value.view(scope,std::stoull(row[1]));
    if(!valid(r,providers.at(module))) return SM_CONFLICT;
    return visit(&r,user);
} catch(...) {return SM_IO_ERROR;}

inline void finish(Store& db,const std::string& id,bool applied,const Row* balance=nullptr) {
    db.sql("BEGIN IMMEDIATE");
    auto state=db.sql("SELECT status FROM journal WHERE id=?",{id});
    require(!state.empty()&&state[0][0]=="prepared","Transaction already resolved");
    // A prepared wallet reservation has no payload until the native effect
    // confirms the actual balance. Never replay a receipt without its money.
    if(applied&&balance)
        db.sql("INSERT OR REPLACE INTO changes VALUES(?,?,?,?,?,?,?)",*balance);
    if(applied) require(db.sql("SELECT 1 FROM changes WHERE id=? AND module IN ('cash_control','save_manager') AND payload=''",{id}).empty(),
                        "Unverified wallet effect. Restore the matching backup.");
    if(applied) {
        db.sql("INSERT OR REPLACE INTO records SELECT owner,module,k,version,revision+1,payload FROM changes WHERE id=?",{id});
        require(db.sql("SELECT 1 FROM changes c LEFT JOIN records r ON r.owner=c.owner AND r.module=c.module AND r.k=c.k "
                       "WHERE c.id=? AND (r.revision IS NOT c.revision+1 OR r.version IS NOT c.version OR r.payload IS NOT c.payload)",
                       {id}).empty(),"Incomplete transaction. Verify the wallet and ownership records.");
    }
    db.sql("DELETE FROM changes WHERE id=?",{id});
    db.sql("DELETE FROM effect_scope WHERE id=?",{id});
    db.sql("UPDATE journal SET status=? WHERE id=?",{applied?"committed":"rolled_back",id});
    db.sql("COMMIT");
    notify(applied?SM_TRANSACTION_COMMITTED:SM_TRANSACTION_FAILED,id.c_str());
}
inline void reconcile(Store& db) {
    for(const auto& op:pending_effects(db)) {
        if(!affects(op)) continue;
        require(!op.disabled,unsupported_save);
        const auto p=providers.find(op.effect);
        require(p!=providers.end()&&p->second.effect,"Restore the missing transaction provider before continuing.");
        auto rc=p->second.effect(op.id.c_str(),1,p->second.user);
        if(rc!=SM_OK&&rc!=SM_MISSING) throw std::runtime_error(recovery_message(db,op.play));
        finish(db,op.id,rc==SM_OK);
    }
}
inline int32_t commit(const SMTransaction* tx) try {
    if(!on_thread()||!ctx.ready) return SM_UNAVAILABLE;
    if(busy) return SM_BUSY;
    Guard guard;
    if(!tx||tx->size<sizeof(*tx)||!tx->session||strcmp(ctx.session,tx->session)||
       !tx->id||!valid_id(tx->id)||!tx->changes||!tx->count||tx->count>64) return SM_INVALID;
    const std::string id=tx->id,effect=tx->effect_provider?tx->effect_provider:"";
    if(!effect.empty()&&(!providers.count(effect)||!providers.at(effect).effect)) return SM_INVALID;
    std::string request=effect+";";
    std::vector<Row> updates;
    std::set<Target> targets;
    bool isolated_fleet=false;
    for(uint32_t i=0;i<tx->count;++i) {
        const auto& r=tx->changes[i];
        const auto target=owner(r.scope);
        if(target.empty()||!r.module_id||!providers.count(r.module_id)||!valid(r,providers.at(r.module_id))||
            r.revision>=INT64_MAX||!targets.emplace(target,r.module_id,r.key).second) return SM_INVALID;
        if(r.scope==SM_PLAYTHROUGH&&!strcmp(r.module_id,"paid_vehicles")) isolated_fleet=true;
        Row change{id,target,r.module_id,r.key,std::to_string(r.version),std::to_string(r.revision),
                   r.length?hex({static_cast<const char*>(r.bytes),r.length}):""};
        for(auto& part:change) request+=part+";";
        if(request.size()>1048576) return SM_INVALID;
        updates.push_back(std::move(change));
    }
    Store db(profile);
    db.sql("BEGIN IMMEDIATE");
    auto previous=db.sql("SELECT request,status FROM journal WHERE id=?",{id});
    if(!previous.empty()) {
        if(previous[0][0]!=request) return SM_CONFLICT;
        return previous[0][1]=="committed"?SM_ALREADY_COMMITTED:previous[0][1]=="prepared"?SM_RECOVERY:SM_CONFLICT;
    }
    // A staged save cannot reopen a playthrough. Refuse the effect before
    // reserving funds or writing a receipt if either side still needs a slot.
    if(effect=="paid_vehicles"&&!ctx.checkpoint[0]&&(isolated_fleet||cash_scope==SM_PLAYTHROUGH))
        return SM_UNAVAILABLE;
    // Keep the caller's idempotency key independent of the changing balance.
    // Reserve the revision before an effect can debit or credit the native slot.
    double global_amount=0;
    const auto capture=[&](Row& row) -> int32_t {
        SMRecord money{};
        auto rc=wallet?wallet->snapshot(tx->id,&money):SM_MISSING;
        if(native_account && rc==SM_MISSING && (wallet||payment_provider(effect))) {
            if(!global.slot||global.revision>=INT64_MAX) return SM_UNAVAILABLE;
            global_amount=*global.slot;
            row={id,owner(SM_PROFILE),"save_manager","global_credits","1",
                 std::to_string(global.revision),credit_bytes(global_amount)};
            return SM_OK;
        }
        if(rc==SM_MISSING&&!native_account) return SM_UNAVAILABLE;
        if(rc!=SM_OK) return rc;
        auto account=owner(money.scope);
        if(account.empty()||!money.module_id||strcmp(money.module_id,"cash_control")||
           !valid(money,providers.at("cash_control"))||!money.length||money.revision>=INT64_MAX)
            return SM_INVALID;
        row={id,account,money.module_id,money.key,std::to_string(money.version),
             std::to_string(money.revision),hex({static_cast<const char*>(money.bytes),money.length})};
        return SM_OK;
    };
    Row reservation;
    if(!effect.empty()&&(wallet||payment_provider(effect))) {
        const auto rc=capture(reservation);
        if(rc==SM_OK) {
            if(!targets.emplace(reservation[1],reservation[2],reservation[3]).second) return SM_INVALID;
            reservation.back().clear();
            updates.push_back(reservation);
        } else if(rc!=SM_MISSING) return rc;
    }
    // Check the entire batch, including the automatically added wallet, under
    // the same write lock used to reserve it. No effect has run at this point.
    check_access(db,targets);
    for(const auto& r:updates) {
        auto rev=db.sql("SELECT revision,version FROM records WHERE owner=? AND module=? AND k=?",{r[1],r[2],r[3]});
        if((rev.empty()?"0":rev[0][0])!=r[5]||(!rev.empty()&&number(rev[0][1])>number(r[4]))) return SM_CONFLICT;
    }
    db.sql("INSERT INTO journal VALUES(?,?,?,?)",{id,effect.empty()?"committed":"prepared",effect,request});
    if(!effect.empty()) {
        const bool native=native_account&&(wallet||payment_provider(effect));
        db.sql("INSERT INTO effect_scope VALUES(?,?,?)",{id,ctx.playthrough,native?"1":"0"});
    }
    for(const auto& r:updates) {
        if(!effect.empty()) db.sql("INSERT INTO changes VALUES(?,?,?,?,?,?,?)",r);
        else db.sql("INSERT OR REPLACE INTO records VALUES(?,?,?,?,?+1,?)",Row(r.begin()+1,r.end()));
    }
    db.sql("COMMIT");
    if(effect.empty()) { notify(SM_TRANSACTION_COMMITTED,tx->id); return SM_OK; }
    auto& p=providers.at(effect);
    auto rc=p.effect(tx->id,0,p.user);
    if(rc!=SM_OK&&rc!=SM_MISSING) {
        const auto message=recovery_message(db,ctx.playthrough);
        stop(message.c_str());
        return SM_RECOVERY;
    }
    Row confirmed;
    if(rc==SM_OK&&!reservation.empty())
        require(capture(confirmed)==SM_OK&&std::equal(reservation.begin(),reservation.end()-1,confirmed.begin()),
                "Wallet changed during a native effect");
    finish(db,id,rc==SM_OK,confirmed.empty()?nullptr:&confirmed);
    if(rc==SM_OK&&!confirmed.empty()&&confirmed[2]=="save_manager") {
        global.persisted=global_amount;
        ++global.revision;
    }
    return rc==SM_OK?SM_OK:SM_IO_ERROR;
} catch(const std::exception& e) {stop(e.what());return SM_RECOVERY;}
  catch(...) {stop("Transaction interrupted. Verify the database and retry recovery.");return SM_RECOVERY;}

inline void open_wallet(double& credits) {
    // Cash Control opens every managed balance through read(), including a
    // missing balance about to be seeded. Otherwise use the profile ledger.
    opening_wallet=true;
    struct Reset { ~Reset(){opening_wallet=false;} } reset;
    native_account=true;
    if(wallet&&wallet->open(&ctx,profile.c_str(),&credits)!=SM_OK) {
        if(!reason.empty()) throw std::runtime_error(reason);
        throw std::runtime_error("Cash Control cannot open this account. Check the profile and reopen the site.");
    }
    if(native_account) open_global(credits);
}
inline void restore(bool defer_ready=false) {
    Guard guard;
    Store db(profile);
    reconcile(db);
    require(wallet||!live.records.count({"cash_control","account"}),
            "This checkpoint requires Cash Control 0.3.6. Restore the matching mods.");
    Records migrated;
    for(const auto& [key,r]:live.records) {
        auto it=providers.find(r.module);
        auto view=r.view();
        if(it==providers.end()) {migrated.emplace(key,r); continue;}
        auto& p=it->second;
        if(r.version==p.data_version) {
            if(!valid(view,p)) throw std::runtime_error(site_error(r.module,"Invalid saved record."));
            require(migrated.emplace(key,r).second,"Conflicting provider data");
        } else {
            Sink sink{it->first,p,migrated};
            if(r.version>=p.data_version||!p.migrate||p.migrate(&view,emit_record,&sink,p.user)!=SM_OK||
               sink.failed||!sink.bytes)
                throw std::runtime_error(site_error(r.module,"Unsupported record version or failed migration."));
        }
    }
    live.records=std::move(migrated);
    for(auto& [key,r]:live.records) {
        auto it=providers.find(r.module);
        if(it==providers.end()) continue;
        auto& p=it->second;
        auto view=r.view();
        if(p.restore&&p.restore(&view,p.user)!=SM_OK)
            throw std::runtime_error(site_error(r.module,"Could not restore the checkpoint."));
    }
    // Restore all records before a provider reads another module's snapshot.
    // No wallet seeding, transactions or ready observers during this pass.
    for(const auto& [module,p]:providers) if(p.prepare_site) {
        bool ok=false;
        try {ok=p.prepare_site(&ctx,p.user)==SM_OK;} catch(...) {}
        if(!ok||!identity_valid) {
            identity_valid=false;
            if(!reason.empty()) throw std::runtime_error(reason);
            throw std::runtime_error(site_error(module,"Could not validate the saved site data."));
        }
    }
    reason.clear(); ctx.ready=1; restored=true;
    if(!defer_ready) notify(SM_SESSION_READY);
}
inline void link(const Id& group,const Id& run,const Id& member) {
    set_id(ctx.group,group); set_id(ctx.run,run); set_id(ctx.member,member);
}
inline void resolve_identity(unsigned role,const Id& group,const Id& run,const Id& member,const LegacySource& source) {
    Guard guard;
    require(role>=SM_SOLO&&role<=SM_GUEST&&ctx.role==SM_UNKNOWN,"Invalid network role");
    require(linking||(group.empty()&&run.empty()&&member.empty()),unsupported_save);
    ctx.role=role;
    Store db(profile);
    set_id(ctx.profile,db.profile_id);
    if(role==SM_GUEST) live={};
    else {
        require(live.profile.empty()||live.profile==db.profile_id,"Checkpoint needs its matching profile database.");
        live.profile=db.profile_id;
        if(live.play.empty()) live.play=resumed ? import_playthrough(db,profile,source) : new_id();
        set_id(ctx.playthrough,live.play); set_id(ctx.checkpoint,live.checkpoint);
        auto row=db.sql("SELECT run,member FROM plays WHERE id=?",{live.play});
        require(linking||row.empty()||row[0][0].empty(),unsupported_save);
        if(!live.checkpoint.empty()) {
            auto cp=db.sql("SELECT play FROM checkpoints WHERE id=?",{live.checkpoint});
            require(!cp.empty()&&cp[0][0]==live.play,"Checkpoint is missing from the index. Recover the matching backup.");
        }
        if(!row.empty()&&!row[0][0].empty())
            require(row[0][0]==run&&row[0][1]==member,"Save membership mismatch");
        require(role==SM_SOLO||run.empty(),"This save is single-player only.");
        link(group,run,member);
    }
    identity_valid=true;
    notify(SM_IDENTITY_RESOLVED);
}
inline void resolve(unsigned role,const Id& group={},const Id& run={},const Id& member={},double* credits=nullptr,
                    const LegacySource& source={}) {
    resolve_identity(role,group,run,member,source);
    const bool opening=credits!=nullptr;
    restore(opening);
    if(opening) {
        // Cash Control needs commit access to seed new accounts. Other providers
        // must not start gameplay until the selected wallet passes recovery.
        open_wallet(*credits);
        notify(SM_SESSION_READY);
    }
}
inline int32_t recover() try {
    if(!on_thread()||!identity_valid||!ctx.profile[0]||(!ctx.ready&&reason.empty())) return SM_UNAVAILABLE;
    if(busy) return SM_BUSY;
    if(restored) {Guard guard;Store db(profile);reconcile(db);ctx.ready=1;reason.clear();notify(SM_SESSION_READY);}
    else restore();
    return SM_OK;
} catch(const std::exception& e) {stop(e.what());return SM_RECOVERY;}
inline int32_t generate(char out[33]) try {
    if(!out) return SM_INVALID;
    strcpy_s(out,33,new_id().c_str());return SM_OK;
} catch(...) {return SM_IO_ERROR;}
inline int32_t launch_info(uintptr_t* site,uint32_t* resume) {
    if(!site||!resume) return SM_INVALID;
    if(!on_thread()||!identity_valid||!active_site||!ctx.session[0]) return SM_UNAVAILABLE;
    *site=active_site;
    *resume=resumed;
    return SM_OK;
}
inline int32_t wallet_scope(const char* session,uint32_t* scope) {
    if(!session||!scope) return SM_INVALID;
    if(!on_thread()||!ctx.ready||opening_wallet||strcmp(session,ctx.session)) return SM_UNAVAILABLE;
    *scope=cash_scope;
    return SM_OK;
}
inline const SMApiWithWallet runtime{{{{SM_API_VERSION,sizeof(SMApiWithWallet),register_provider,
                                       context,read,commit,recover,generate},launch_info},fail_site},wallet_scope};
inline const SMApi& api=runtime.site.launch.base;

struct StagedCheckpoint {
    Id checkpoint;
    std::vector<std::string> rows;
};
inline StagedCheckpoint stage(Store& db,const Id& run,const Id& member,const fs::path& map,
                              const std::string& name,size_t available=native_limit) {
    require(linking||(run.empty()&&member.empty()),unsupported_save);
    require(ctx.ready&&ctx.role!=SM_GUEST&&!busy&&flush_wallet(),"Session cannot save");
    Guard guard;
    Snapshot next=live;
    next.checkpoint=new_id();
    notify(SM_CHECKPOINT_PREPARING,next.checkpoint.c_str());
    for(const auto& [module,p]:providers) {
        if(!p.collect||!(p.scope_mask&1)) continue;
        for(auto it=next.records.begin();it!=next.records.end();) {
            if(it->second.module==module) it=next.records.erase(it);
            else ++it;
        }
        Sink sink{module,p,next.records};
        if(p.collect(&ctx,emit_record,&sink,p.user)!=SM_OK||sink.failed) {
            if(sink.bytes>provider_limit)
                throw CapacityError(module+" needs "+std::to_string(sink.bytes)+" bytes. Reduce this provider's saved data below 128 KiB and retry.");
            throw std::runtime_error(module+" could not collect its checkpoint. Check Save Manager recovery.");
        }
    }
    auto rows=next.encode(available);
    const auto packed=pack_rows(rows);
    db.sql("BEGIN IMMEDIATE");
    db.sql("INSERT INTO pending VALUES(?,?,?,?,?,'',?,?)",
        {next.checkpoint,next.play,ctx.session,run,member,map.u8string(),name});
    db.sql("INSERT INTO pending_data(id,rows) VALUES(?,?)",{next.checkpoint,packed});
    db.sql("COMMIT");
    return {next.checkpoint,std::move(rows)};
}
}
