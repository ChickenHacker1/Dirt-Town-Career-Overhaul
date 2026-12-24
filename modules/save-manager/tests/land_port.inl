// Verify that legacy title rows copied by native collection cannot leak into a checkpoint.
{
    NativeString rows[]={{"land_ownership:title2:profile",29,{}},{"stock",5,{}},{"land_job_sites:repair1:legacy",29,{}}};
    static int removed=0;
    destroy_string=[](NativeString*){++removed;};
    NativeRange range{reinterpret_cast<uintptr_t>(rows),3,3};
    strip_legacy_rows(range);
    assert(removed==2 && range.count==1 && !strcmp(rows[0].data,"stock"));
}
// Exercise the shipped land DLL with missions and cash, with or without the shop.
const auto provider_export = reinterpret_cast<SMGetProviderFn>(GetProcAddress(parcels,"SMGetProvider"));
assert(provider_export && !provider_export(nullptr));
SMApi short_api=sm::api;
short_api.size=sizeof short_api;
assert(!provider_export(&short_api));
short_api.size=sizeof(SMApiWithLaunch);
assert(!provider_export(&short_api));
const auto lookup = reinterpret_cast<LO_GetApiFn>(GetProcAddress(parcels,"LO_GetApi"));
assert(lookup);
const auto* market = lookup(1);
const auto* rights = reinterpret_cast<const LO_ApiV3*>(lookup(3));
assert(market && rights);
auto& cash_slot = *reinterpret_cast<double*>(world+0x114D0);
*reinterpret_cast<float*>(world+0x3A24)=1;
auto rect = reinterpret_cast<int*>(world+0x2C20);
rect[2]=rect[3]=256;
auto sidecar = current.map;
sidecar.replace_extension(".land-ownership.toml");
std::ofstream(sidecar) << "format = 1\nnext_id = 4\nwork_policy = 'fine'\n"
    "[[parcels]]\nid = 1\nstarts_player_owned = false\nvalue = 100\nsale_availability = 'always'\n"
    "boundary = [[0,0],[10,0],[10,10],[0,10]]\n"
    "[[parcels]]\nid = 2\nstarts_player_owned = true\nvalue = 20\n"
    "boundary = [[20,20],[30,20],[30,30],[20,30]]\n"
    "[[parcels]]\nid = 3\nstarts_player_owned = false\nvalue = 0\nsale_availability = 'always'\n"
    "boundary = [[40,40],[50,40],[50,50],[40,50]]\n";
const auto buy = [&]{return market->buy(site,1);};
const auto sell = [&]{return market->sell(site,1);};
const auto owns = [&](int parcel) {
    bool owned=false;
    assert(market->find_by_id(site,parcel,[](const LO_Parcel* p,void* user){
        *static_cast<bool*>(user)=p->player_owned!=0;
    },&owned)==LO_OK);
    return owned;
};
const auto rules=current.map.parent_path()/"Quarry.dynamic-missions.toml";
const auto require_purchase=[&](int parcel) {
    std::ofstream(rules)<<"format = 1\ndynamic_mission_ids = [10]\n[requirements.10]\nvehicle_categories = []\n"
        "[parcel_purchase_unlocks]\n10 = "<<parcel<<"\n";
};
const auto unlock=[&]{return jobs->unlock_offer(site,10);};
require_purchase(1);
// A retail fleet needs a real station tick on New. Resume an imported wallet
// in that case. Without the shop, test a fresh isolated account directly.
if (!paid || world_action) open({},false,true,paid!=nullptr,"630.25");
else open({"cash_control:1:"+std::string(32,'c')+":630.25"});
assert(sm::ctx.ready && !owns(1) && owns(2) && buy()==LO_CASH_UNAVAILABLE && cash_slot==630.25);
assert(market->set_owned(site,2,0)==LO_OK);
writer_ok=false;
assert(save(true,"land-first.save").empty());
writer_ok=true;
assert(!sm::ctx.checkpoint[0] && !fs::exists(current.profile/"saves/land-first.save"));
assert(buy()==LO_CASH_UNAVAILABLE && cash_slot==630.25);
auto earlier = save(false,"land-first.save");
assert(unlock()==DM_RESULT_LOCKED);
assert(buy()==LO_OK && cash_slot==530.25 && owns(1) && buy()==LO_ALREADY_OWNED);
assert(rights->set_resale_permission(site,1,0)==LO_OK && sell()==LO_RESALE_DISABLED);
assert(unlock()==DM_RESULT_OK);
sm::close();
assert(buy()==LO_UNAVAILABLE);
open(earlier);
assert(cash_slot==530.25 && owns(1) && !owns(2) && sell()==LO_RESALE_DISABLED);
mission_frame(site);
assert(status()==DM_OFFER_QUEUED || status()==DM_OFFER_PENDING);
assert(unlock()==DM_RESULT_OK);
assert(buy()==LO_ALREADY_OWNED && cash_slot==530.25);
assert(rights->clear_resale_permission(site,1)==LO_OK && sell()==LO_OK && cash_slot==630.25);
sm::close();
open(earlier);
assert(!owns(1) && unlock()==DM_RESULT_OK && cash_slot==630.25);
if (world_action) {
    // Start with a checkpoint that predates both purchases. Rewinding must
    // retain both durable assets and their shared wallet's latest revision.
    assert(world_action(site,3) && world_action(site,4)==1 && cash_slot==530.25);
    assert(buy()==LO_OK && cash_slot==430.25);
    save(true,"land-and-vehicle.save");
    sm::close();
    open(earlier);
    assert(owns(1) && world_action(site,4)==1 && cash_slot==430.25);
    assert(world_action(site,5)==33 && world_action(site,6) && !world_action(site,4) && cash_slot==463.25);
    assert(sell()==LO_OK && cash_slot==563.25);
    std::puts("Vehicle and land purchases, combined wallet rewind and both sales passed.");
}
const double after_sales=cash_slot;
const auto sold=save(true,"land-sold.save");
// Model an older career with only checkpoint purchase evidence. Reading the
// newer checkpoint must preserve that evidence for later rewinds.
sm::Store(current.profile).sql("DELETE FROM records WHERE owner=? AND module='land_ownership' AND k='purchases'",
                              {sm::owner(SM_PLAYTHROUGH)});
sm::close();
open(sold);
assert(sm::ctx.ready && !owns(1));
sm::close();
open(earlier);
assert(unlock()==DM_RESULT_OK && cash_slot==after_sales);
sm::close();
if (!paid || world_action) open({},false,true,paid!=nullptr,"55");
else open({"cash_control:1:"+std::string(32,'d')+":55"});
assert(!owns(1) && owns(2));
const auto other=save(true,"land-other.save");
assert(buy()==LO_INSUFFICIENT_FUNDS && cash_slot==55);
assert(unlock()==DM_RESULT_LOCKED && market->set_owned(site,1,1)==LO_OK);
assert(owns(1) && unlock()==DM_RESULT_LOCKED);
sm::close();
open(other);
assert(owns(1) && unlock()==DM_RESULT_LOCKED);
sm::close();
require_purchase(2);
open(other);
assert(owns(2) && unlock()==DM_RESULT_LOCKED);
sm::close();
require_purchase(3);
open(other);
assert(!owns(3) && unlock()==DM_RESULT_LOCKED && market->buy(site,3)==LO_OK && cash_slot==55);
sm::close();
open(other);
assert(owns(3) && unlock()==DM_RESULT_OK && cash_slot==55);
sm::close();
// Free purchases are possible even before the first managed checkpoint.
open({"stock"});
assert(!owns(3) && unlock()==DM_RESULT_LOCKED && market->buy(site,3)==LO_OK);
const auto free_start=save(false,"land-zero.save");
sm::close();
open(free_start);
assert(owns(3) && unlock()==DM_RESULT_OK);
sm::close();
require_purchase(1);
std::puts("Mission 10 survived rewind, resale and legacy import. Starter, grant, refused and zero-price trades passed.");
open(sold);
assert(!owns(1) && !owns(2) && cash_slot==after_sales);
sm::Store(current.profile).sql("UPDATE records SET revision=revision+1 WHERE module='land_ownership' AND owner=?",
                              {sm::owner(SM_PLAYTHROUGH)});
assert(buy()==LO_CONFLICT && cash_slot==after_sales);
sm::close();
open(earlier);
assert(!owns(1) && cash_slot==after_sales);
if (!paid || world_action) {
    // A newer wallet revision must reject the parcel purchase before the
    // native debit, even if the title revision itself is current.
    sm::Store db(current.profile);
    const auto owner=sm::owner(SM_PLAYTHROUGH);
    db.sql("UPDATE records SET revision=revision+1 WHERE module='cash_control' AND owner=?",{owner});
    assert(buy()==LO_CONFLICT && cash_slot==after_sales);
    sm::close();
    open(earlier);
    assert(!owns(1) && cash_slot==after_sales);
}
sm::close();
std::puts("Parcel purchase, resale, permission, stale revision, checkpoint rewind and independent wallet tests passed.");
std::ofstream(rules)<<"format = 1\n";

uint64_t seed=14695981039346656037ULL;
const auto relative=sidecar.lexically_relative(current.profile.parent_path());
for(auto c:relative.native()) {seed^=c;seed*=1099511628211ULL;}
const auto scope=std::to_string(seed)+":";
const std::string old(32,'a');
#include "combined_capacity.inl"
const auto owned_file=current.profile/"player/owned.toml";
std::ofstream(owned_file)<<"start = 1\ncredits = 500\nclasses = []\n";
const auto write_global=[&](bool refuse) {
    const auto filename=owned_file.u8string();
    NativeString path{filename.data(),filename.size(),{}};
    const auto data="start = 1\ncredits = "+std::to_string(cash_slot)+"\nclasses = []\n";
    refuse_profile=refuse;
    const bool ok=profile_write(&path,data.data(),data.size());
    refuse_profile=false;
    return ok;
};
open({"cash_control:1:global"});
assert(cash_slot==500 && !owns(1));
const auto global_save=save(false,"land-global.save");
assert(buy()==LO_OK && owns(1) && cash_slot==400);
assert(!write_global(true));
sm::close();
open(global_save); // Dirt Town still supplies the last native balance of $500.
std::printf("After refused profile write: parcel owned %d, balance %.2f\n",int(owns(1)),cash_slot);
std::fflush(stdout);
assert(owns(1) && cash_slot==400 && buy()==LO_ALREADY_OWNED);
// An ordinary balance change is part of the same global account.
cash_slot+=12.25;
frame(site);
sm::close();
open(global_save);
assert(owns(1) && cash_slot==412.25);
cash_slot-=12.25;
frame(site);
assert(write_global(false) && profile_data.find("400.000000")!=profile_data.npos);
const auto after_buy=save(true,"after-global-buy.save");
sm::close();
native_credits=400;
open(after_buy);
assert(cash_slot==400 && owns(1) && sell()==LO_OK && cash_slot==500);
assert(!write_global(true));
sm::close();
open(global_save);
assert(cash_slot==500 && !owns(1));
sm::close();
native_credits=500;
std::ofstream(owned_file)<<"start = 1\ncredits = 500\nclasses = ['land_ownership:title2:"<<scope<<old<<":1:1']\n";
const auto identity="land_ownership:save2:"+old+":"+scope+"0";
const auto flags="land_ownership:1:"+scope+"1-,2+,";
const auto fine="land_ownership:work1:"+scope+old+":1:cells:20/2/-4,";
open({identity,flags,fine,"land_ownership:title2:"+scope+old+":1:0"});
assert(owns(1) && sell()==LO_CASH_UNAVAILABLE);
const auto imported=save(true,"land-import.save");
*reinterpret_cast<uint32_t*>(world+0x174BC)=19000;
land_tick(site);
assert(cash_slot==0);
sm::close();
open(imported);
assert(owns(1) && cash_slot==0); // A stale native profile cannot undo the fine.
sm::close();
std::ofstream(owned_file)<<"start = 1\ncredits = 500\nclasses = ['land_ownership:profile1:"<<scope<<"1:1']\n";
open({flags});
assert(buy()==LO_UNAVAILABLE);
save(false,"land-adopt.save");
land_tick(site);
assert(owns(1));
sm::close();
terrain="second independent terrain";
open({flags});
assert(!owns(1));
sm::close();
terrain="terrain A";
// The old repair row must survive collection and settle once against the managed wallet.
const auto repair="land_job_sites:repair1:"+scope+"36/2/0/26.5/22.5/1/4.05,";
const auto* inspections=reinterpret_cast<const LO_ApiV8*>(lookup(8));
// Let Dynamic Missions publish the active grading job on the unowned parcel.
world[0x5F34]=1;
*reinterpret_cast<int*>(task)=1;
*reinterpret_cast<float*>(task+0x140)=*reinterpret_cast<float*>(task+0x144)=22.5f;
*reinterpret_cast<float*>(task+0x14C)=2;
*reinterpret_cast<float*>(task+0x150)=4;
uint8_t required=0;
int64_t penalty=0;
auto submit=[&](int64_t price) {
    return inspections->submit_priced_job(site,10,price,&penalty,[](const LO_JobRepair*,void*){},nullptr,
        [](const LO_JobRepair*,uint32_t,double,void*)->int64_t{return 70;},nullptr);
};
open({identity,"land_ownership:1:"+scope+"1-,2-,",repair,"dynamic_missions:2:decisions","dynamic_missions:2:10:accepted","cash_control:1:"+std::string(32,'e')+":200"});
assert(inspections->base.base.needs_job_inspection(site,10,&required)==LO_OK && required);
assert(status()==DM_OFFER_ACCEPTED && !owns(1) && cash_slot==200 && payments==0);
const auto pending=save(false,"land-job.save");
// A later title conflict must suspend an already active mission and wallet.
const auto balances=[&] {
    return sm::Store(current.profile).sql("SELECT owner,module,k,revision,payload FROM records ORDER BY owner,module,k");
};
const auto blocked_write=[&] {
    const auto filename=owned_file.u8string();
    NativeString dest{filename.data(),filename.size(),{}};
    const std::string data="start = 1\ncredits = 333\nclasses = []\n";
    assert(!profile_write(&dest,data.data(),data.size()));
    assert(sm::wallet->flush()!=SM_OK);
    assert(!collect<0>(site,0,0) && !collect<1>(site,0,0));
};
assert(market->set_owned(site,3,1)==LO_OK);
sm::Store(current.profile).sql("UPDATE records SET revision=revision+1 WHERE module='land_ownership' AND k='titles' AND owner=?",
                              {sm::owner(SM_PLAYTHROUGH)});
const auto before_conflict=balances();
assert(buy()==LO_CONFLICT && !sm::ctx.ready && sm::reason.find("Land Ownership")!=std::string::npos);
assert(sm::recover()!=SM_OK);
pay(site,0);
assert(cash_slot==200 && !payments);
cash_slot+=1; // Even an external balance change must not flush to the wallet.
frame(site);
blocked_write();
assert(balances()==before_conflict);
const std::string failed_session=sm::ctx.session;
sm::close();
open(pending);
assert(sm::runtime.site.fail_site(failed_session.c_str(),"land_ownership","Stale failure.")==SM_UNAVAILABLE);
assert(sm::ctx.ready && status()==DM_OFFER_ACCEPTED && cash_slot==200);
std::puts("Live land conflict stopped rewards and wallet writes until a clean reload.");
// Use the mission DLL's task hook. The inspection quote and a stale
// confirmation must both leave the reward in the selected account.
pay(site,0);
assert(payments==1 && cash_slot==225.50);
assert(submit(-1)==LO_CONFLICT && penalty==70 && cash_slot==225.50);
assert(submit(69)==LO_CONFLICT && penalty==70 && cash_slot==225.50);
assert(submit(70)==LO_OK && cash_slot==155.50);
assert(buy()==LO_OK && owns(1) && cash_slot==55.50);
// Close without another terrain write. All three transactions must already
// be durable, including the title, task receipt and inspection receipt.
sm::close();
open(pending);
assert(inspections->base.base.needs_job_inspection(site,10,&required)==LO_OK && required);
assert(status()==DM_OFFER_ACCEPTED && owns(1) && cash_slot==55.50);
pay(site,0);
assert(payments==1 && cash_slot==55.50);
assert(submit(-1)==LO_OK && penalty==0 && cash_slot==55.50);
assert(buy()==LO_ALREADY_OWNED && cash_slot==55.50);
assert(sell()==LO_OK && cash_slot==155.50);
const auto settled=save(true,"land-settled.save");
sm::close();
open(settled);
assert(!owns(1) && cash_slot==155.50);
sm::close();
std::puts("Mission reward, rejected quote, damage payment, parcel trade, rewind and resale passed on one wallet.");
// A known row prefix can still hide a bad map identity. Check both the
// native credit hook and durable records before and after a failed launch.
const auto before_failure=balances();
const auto paid_before=payments;
const auto journal_before=sm::Store(current.profile).sql("SELECT id,status FROM journal ORDER BY id");
rect[2]=0; // Site identity must be checked even before terrain bounds are ready.
open({"land_ownership:save2:broken",flags,"dynamic_missions:2:decisions","dynamic_missions:2:10:accepted",
      "cash_control:1:"+std::string(32,'e')+":200"});
const double blocked_balance=cash_slot;
pay(site,0);
frame(site);
std::printf("Invalid land record: ready=%u, credits %.2f -> %.2f, payouts %d, records changed %d\n",
            sm::ctx.ready,blocked_balance,cash_slot,payments-paid_before,int(balances()!=before_failure));
std::fflush(stdout);
assert(!sm::ctx.ready && sm::reason.find("Land Ownership")!=std::string::npos);
assert(sm::recover()!=SM_OK && !sm::ctx.ready && buy()==LO_UNAVAILABLE);
assert(payments==paid_before && cash_slot==blocked_balance && balances()==before_failure);
blocked_write();
sm::close();
open({identity,identity,flags,"cash_control:1:"+std::string(32,'f')+":251"});
assert(!sm::ctx.ready && sm::reason.find("Duplicate parcel identity")!=std::string::npos);
assert(balances()==before_failure); // No new wallet seeded for the failed site.
assert(sm::Store(current.profile).sql("SELECT id,status FROM journal ORDER BY id")==journal_before);
sm::close();
open(settled);
assert(sm::ctx.ready && cash_slot==155.50 && !owns(1));
rect[2]=256;
land_tick(site);
sm::close();
world[online_offset]=world[0x15B39]=1;
open(earlier);
assert(sm::ctx.ready && buy()==LO_UNAVAILABLE);
const auto hosted=save(true,"land-host.save");
sm::close();
world[0x15B39]=0;
open(hosted);
assert(sm::ctx.ready && buy()==LO_UNAVAILABLE);
sm::close();
world[online_offset]=0;
open({identity,identity,flags});
assert(!sm::ctx.ready && buy()==LO_UNAVAILABLE && sm::reason.find("Land Ownership")!=std::string::npos);
alignas(16) char failed_state[collected_offset+sizeof(NativeRange)]{};
assert(!collect<0>(site,0,reinterpret_cast<uintptr_t>(failed_state)));
sm::close();
if (world_action) {
    const auto settings=reinterpret_cast<const char*(*)()>(GetProcAddress(paid,"IsolatedSettings"))();
    open({settings,"dynamic_missions:2:decisions","dynamic_missions:2:10:accepted",
          "cash_control:1:"+std::string(32,'b')+":1000"});
    assert(sm::ctx.ready && status()==DM_OFFER_ACCEPTED && !owns(1));
    save(false,"fleet-first.save");
    assert(world_action(site,3) && cash_slot==900);
    const auto fleet_save=save(true,"fleet-job.save");
    const auto fleet_owner=sm::owner(SM_PLAYTHROUGH);
    const auto failed_fleet=[&] {
        assert(!sm::ctx.ready && sm::reason.find("Paid Vehicles")!=std::string::npos);
        const auto before=balances();
        const auto cash=cash_slot;
        const auto paid_count=payments;
        assert(sm::recover()!=SM_OK && !world_action(site,3) && !world_action(site,6));
        pay(site,0);
        assert(buy()==LO_UNAVAILABLE && cash_slot==cash && payments==paid_count);
        frame(site);
        blocked_write();
        assert(!sm::ctx.ready && balances()==before);
    };
    // Stale inventory must stop the session immediately, before another save attempt.
    sm::Store(current.profile).sql("UPDATE records SET revision=revision+1 WHERE module='paid_vehicles' "
                                   "AND k='isolated' AND owner=?",{fleet_owner});
    const auto before_trade=balances();
    assert(!world_action(site,3) && cash_slot==900);
    failed_fleet();
    assert(balances()==before_trade);
    sm::close();
    open(fleet_save);
    assert(sm::ctx.ready && world_action(site,4)==1 && cash_slot==900);
    sm::close();
    // A corrupt ledger must be rejected before the wallet or the station starts.
    const auto replace_inventory=[&](const std::string& bytes) {
        sm::Store(current.profile).sql("UPDATE records SET payload=? WHERE module='paid_vehicles' "
                                      "AND k='isolated' AND owner=?",{bytes,fleet_owner});
    };
    const auto good=sm::Store(current.profile).sql("SELECT payload FROM records WHERE module='paid_vehicles' "
                                                  "AND k='isolated' AND owner=?",{fleet_owner}).at(0).at(0);
    replace_inventory("ffff");
    const auto damaged=balances();
    open(fleet_save);
    failed_fleet();
    assert(cash_slot==0 && balances()==damaged);
    sm::close();
    // A checkpoint with the ledger marker cannot silently create a new fleet.
    const auto rename_inventory=[&](const char* from,const char* to) {
        sm::Store(current.profile).sql("UPDATE records SET k=? WHERE module='paid_vehicles' AND k=? AND owner=?",
                                       {to,from,fleet_owner});
    };
    rename_inventory("isolated","unavailable");
    open(fleet_save);
    failed_fleet();
    sm::close();
    rename_inventory("unavailable","isolated");
    replace_inventory(good);
    open(fleet_save);
    assert(sm::ctx.ready && world_action(site,4)==1 && cash_slot==900 && !owns(1));
    pay(site,0);
    assert(cash_slot==925.50 && buy()==LO_OK && cash_slot==825.50);
    const auto recovered=save(false,"fleet-recovered.save");
    sm::close();
    open(recovered);
    assert(owns(1) && cash_slot==825.50 && world_action(site,4)==1);
    sm::close();
    std::puts("Fleet conflict and invalid inventory stopped payouts, titles and saves until clean reopen.");
}
// Simulate losing only the global credit row while finalizing the title.
// Neither change can commit. Protect this account but allow isolated play.
open(global_save);
cash_slot=500;
frame(site);
assert(sm::ctx.ready && !owns(1));
const auto before_lost_debit=balances();
sm::Store(current.profile).sql("CREATE TRIGGER skip_debit BEFORE INSERT ON records WHEN NEW.module='save_manager' "
                               "AND NEW.k='global_credits' BEGIN SELECT RAISE(IGNORE); END");
assert(buy()!=LO_OK && !sm::ctx.ready);
sm::Store(current.profile).sql("DROP TRIGGER skip_debit");
assert(balances()==before_lost_debit && sm::recover()!=SM_OK);
sm::close();
open(global_save);
assert(!sm::ctx.ready);
sm::close();
open({"cash_control:1:global"});
assert(!sm::ctx.ready);
sm::close();
open(earlier);
assert(sm::ctx.ready && cash_slot==after_sales);
sm::close();
std::puts("Lost global debit rolled back the title and protected only the affected account.");
fs::rename(sidecar,sidecar.wstring()+L".disabled");
open({"cash_control:1:"+std::string(32,'c')+":630.25"});
auto plain=save(true,"without-parcels.save");
std::puts("Plain site without authored parcels saved successfully.");
sm::Decoder decoded;
for(const auto& row:plain) decoded.take(row);
assert(!decoded.finish().records.count({"land_ownership","parcels"}));
sm::close();
open({"land_ownership:future:123"});
assert(!sm::ctx.ready && buy()==LO_UNAVAILABLE);
sm::close();
std::puts("Scoped profile migration, one-time shared title claim, fine replay, host/guest and unknown land data checks passed.");
session=nullptr;
