// Test both shipping DLLs together before the simulated native-machine run.
const std::vector<std::string> legacy{
    "paid_vehicles:profile1:hauler:9", "paid_vehicles:2:73617665:hauler:2", "paid_vehicles:placed1:-",
    "dynamic_missions:2:decisions","dynamic_missions:2:10:unlocked"
};
// Filtering must preserve the order and inline storage of ordinary classes.
{
    NativeString rows[4]{};
    rows[0]={"paid_vehicles:profile1:hauler:0",strlen("paid_vehicles:profile1:hauler:0"),{}};
    strcpy_s(rows[1].storage,"dozer");
    rows[1].data=rows[1].storage; rows[1].size=5;
    rows[2]=rows[0]; rows[3]={"abc",3,{}};
    static int removed;
    destroy_string=[](NativeString*){++removed;};
    NativeRange range{reinterpret_cast<uintptr_t>(rows),4,4};
    strip_legacy_rows(range);
    assert(removed==2 && range.count==2 && rows[0].data==rows[0].storage &&
           !strcmp(rows[0].data,"dozer") && !strcmp(rows[1].data,"abc"));
}
const auto fleet_key=std::make_pair(std::string("paid_vehicles"),std::string("fleet"));
if (!world_action) {
    open(legacy);
    assert(sm::ctx.ready && status()==DM_OFFER_PENDING);
    const auto rows=save(false,"both.save");
    sm::close();
    open(rows);
    assert(sm::ctx.ready && sm::live.records.at(fleet_key).value=="fleet\nplaced1:-\n2:73617665:hauler:2\n");
    sm::close();
    open({"paid_vehicles:2:73617665:dozer:99"});
    assert(!sm::ctx.ready && !collect<0>(site,0,0) && !collect<1>(site,0,0));
    sm::close();
    std::puts("Shipping Paid Vehicles + Dynamic Missions discovery, launch sections, migration, reload and invalid fleet refusal passed.");
    return 0;
}
const auto action=[&](int op) {return world_action(site,op);};
auto& balance=*reinterpret_cast<double*>(world+0x114D0);
native_credits=600;
world[online_offset]=world[0x15B39]=1;
open({},false,true,true);
assert(sm::ctx.role==SM_HOST && action(5)==33 && !action(4));
assert(!action(3) && !action(4) && balance==600);
writer_ok=false;
assert(save(false,"failed-first.save").empty());
writer_ok=true;
assert(!action(3) && !action(4) && balance==600);
const auto host_new=save(false,"first.save");
writer_ok=false;
assert(save(true,"failed-later.save").empty());
writer_ok=true;
assert(action(3) && action(4)==1 && balance==500);
sm::close();
open({},false,true,true);
assert(action(5)==33 && !action(4) && !action(3) && balance==500);
assert(action(9) && action(4)==1 && action(10)); // Free grant cannot unlock the ledger for trades.
assert(!action(6) && !action(3) && action(4)==1 && balance==500);
sm::close();
open(host_new);
assert(action(4)==1 && action(5)==33 && balance==500);
sm::close();
std::puts("Host New draft, same-map playthrough isolation and purchase after an older checkpoint passed.");
auto input=legacy;
input.emplace_back(reinterpret_cast<const char*(*)()>(GetProcAddress(paid,"IsolatedSettings"))());
world[online_offset]=world[0x15B39]=1;
open(input);
assert(sm::ctx.role==SM_HOST && action(4)==2 && action(5)==42 && !action(7));
assert(!action(6) && !action(3) && action(4)==2 && balance==500);
const auto prior=save(false,"prior-fleet.save");
assert(action(3) && action(4)==3 && balance==400);
const auto host_save=save(true,"host-fleet.save");
sm::close();
world[0x15B39]=0;
open(host_save);
assert(sm::ctx.role==SM_GUEST && sm::live.records.empty() && !action(4) && action(5)==75 && !action(7));
assert(action(3) && action(4)==1 && balance==300);
sm::close();
open(host_save);
{
    sm::Guard busy;
    assert(!action(6) && action(4)==1 && balance==300);
}
assert(action(4)==1 && action(6) && !action(4) && balance==375);
sm::close();
open(host_save);
assert(!action(4));
sm::close();
world[0x15B39]=1;
open(host_save);
assert(action(4)==3 && action(5)==42);
sm::close();
open(prior);
assert(action(4)==3 && balance==375); // Older terrain must not rewind the purchase.
assert(action(6) && action(4)==2 && balance==417);
sm::close();
open(host_save);
assert(action(4)==2 && balance==417); // A sale stays final on newer terrain too.
world[online_offset]=0;
assert(!action(3) && balance==417);
sm::close();
open(input);
assert(action(4)==2); // Reopening the original still sees the settled fleet.
sm::close();
open({"paid_vehicles:1:hauler"});
assert(!action(4)); // Sold on this local profile
sm::close();
{
    sm::Store db(current.profile);
    assert(db.sql("SELECT k FROM records WHERE module='paid_vehicles' AND k LIKE 'trade.%'").size()==5);
}
std::puts("Hosted isolated fleet, private guest trade, reconnect, older save, late role and sale tombstone passed.");

std::ofstream(current.map.parent_path()/"Quarry.dynamic-missions.toml") <<
    "format = 1\ndynamic_mission_ids = [10]\n[requirements.10]\nvehicle_categories = []\n"
    "[mission_vehicles.10]\nmodel = 'dozer'\nspawn = true\ngrant_access = true\nx = 48.0\nz = 88.0\nyaw = 90.0\n";
uint8_t completed{};
*reinterpret_cast<NativeRange*>(world+0x2408)={reinterpret_cast<uintptr_t>(&completed),1,1};
const auto step=[&] {
    ++*reinterpret_cast<uint32_t*>(world+0x174BC);
    mission_frame(site);
};
const auto mission_state=[&]() -> const std::string& {
    return sm::live.records.at({"dynamic_missions","state"}).value;
};
open(input);
assert(action(7) && status()==DM_OFFER_PENDING && !action(8));
assert(jobs->decide_offer(site,10,DM_OFFER_ACCEPTED)==DM_RESULT_OK);
step();
assert(action(1)==1 && !action(2) && status()==DM_OFFER_ACCEPTED);
const auto waiting=save(false,"waiting.save");
Sleep(5100);
step();
assert(action(1)==2 && action(2) && !action(8));
const auto delivered=save(true,"delivered.save");
sm::close();
open(waiting);
assert(mission_state().find("10:vehicle_pending")!=std::string::npos);
step();
assert(action(1)==2 && action(2)); // Same named vehicle, no duplicate spawn
sm::close();
open(delivered);
assert(mission_state().find("vehicle_pending")==std::string::npos && !action(2));
step();
assert(action(1)==2 && action(2) && !action(8));
const auto* v2=reinterpret_cast<const DMMissionApiV2*>(jobs);
assert(v2->abandon_offer(site,10)==DM_RESULT_OK);
Sleep(550);
step();
assert(!action(2) && !action(8) && action(1)==2 && balance==417);
sm::close();
assert(sm::providers.at("paid_vehicles").effect("unconfirmed",1,nullptr)==SM_RECOVERY && balance==417);
std::puts("Mission delivery dm_10 refused, retried, loaned, saved, reopened and revoked without ownership or duplicate spawn.");
