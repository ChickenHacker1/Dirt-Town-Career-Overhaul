// Real Cash Control and mission DLLs, with both the released vehicle DLL and
// its production shop logic bound to a synthetic native station.
auto& balance = *reinterpret_cast<double*>(world+0x114D0);
auto get_cash = reinterpret_cast<CCGetCashApiFn>(GetProcAddress(money,"CCGetCashApi"));
assert(get_cash);
const auto* account = get_cash(CC_CASH_API_V1);
double* slot = nullptr;
const auto active = [&] { return account->balance_slot(site,&slot); };
const auto action = [&](int op) { return world_action(site,op); };
const auto file_name = current.profile / "player/owned.toml";
const auto dest = file_name.u8string();
NativeString path{dest.data(),dest.size(),{}};
const auto write_cash = [&] {
    auto payload = "start = 1\ncredits = "+std::to_string(balance)+"\nclasses = ['stock']\n";
    return profile_write(&path,payload.data(),payload.size());
};
const std::string guid(32,'a');
const auto legacy = "cash_control:1:"+guid+":100";
std::ofstream(file_name) << "start = 1\ncredits = 500\n[cash_control]\nversion = 1\n[cash_control.balances]\n"
    << "'save/" << guid << "' = 320.25\n";
const auto durable = [](unsigned scope, const std::string& key) {
    double value = 0;
    assert(sm::read("cash_control",scope,key.c_str(),[](const SMRecord* r,void* out)->int32_t {
        assert(r->revision && r->length==sizeof(double));
        std::memcpy(out,r->bytes,r->length);
        return SM_OK;
    },&value)==SM_OK);
    return value;
};
assert(active()==CC_CASH_UNAVAILABLE);
// The shipping provider must reject a damaged personal inventory even before
// the first station tick. Opening the wallet would otherwise seed a new balance.
{
    sm::Store db(current.profile);
    const auto personal=std::string("profile/")+db.profile_id;
    db.sql("INSERT INTO records VALUES(?,'paid_vehicles','personal',2,1,'ffff')",{personal});
    open({},false,true,false,"810");
    assert(!sm::ctx.ready && sm::reason.find("Paid Vehicles")!=std::string::npos);
    assert(active()==CC_CASH_UNAVAILABLE && !write_cash() && sm::recover()!=SM_OK);
    assert(db.sql("SELECT k FROM records WHERE module='cash_control'").empty());
    sm::close();
    open({},false,true,true,"810");
    assert(sm::ctx.ready && balance==810 && active()==CC_CASH_ACTIVE);
    sm::close();
    world[online_offset]=1;
    world[0x15B39]=0;
    open({});
    assert(!sm::ctx.ready && sm::ctx.role==SM_GUEST && !write_cash());
    sm::close();
    world[online_offset]=0;
    db.sql("DELETE FROM records WHERE owner=? AND module='paid_vehicles' AND k='personal'",{personal});
    std::puts("Invalid personal fleet blocked a new wallet and guest, independent isolated fleet opened.");
}
open({legacy,"dynamic_missions:2:decisions","dynamic_missions:2:10:unlocked"});
assert(sm::ctx.ready && status()==DM_OFFER_PENDING && balance==320.25 && active()==CC_CASH_ACTIVE && slot==&balance);
const auto before = save(false,"prior.save");
sm::Decoder checkpoint;
for (const auto& row:before) checkpoint.take(row);
const auto key = checkpoint.finish().records.at({"cash_control","account"}).value.substr(7);
assert(key.size()==64);
assert(jobs->decide_offer(site,10,DM_OFFER_ACCEPTED)==DM_RESULT_OK);
pay(site,0);
pay(site,0);
assert(payments==1 && balance==345.75 && durable(SM_PROFILE,key)==345.75);
if (world_action) {
    assert(action(3) && action(4)==1 && balance==245.75 && durable(SM_PROFILE,key)==245.75);
    assert(action(6) && !action(4) && balance==320.75 && durable(SM_PROFILE,key)==320.75);
}
const double expected=balance;
sm::close(); // No checkpoint or native profile save after the reward and trade.
open(before);
assert(balance==expected && status()==DM_OFFER_PENDING);
assert(jobs->decide_offer(site,10,DM_OFFER_ACCEPTED)==DM_RESULT_OK);
pay(site,0);
assert(payments==1 && balance==expected);
balance-=4;
refuse_profile=true;
assert(!write_cash());
refuse_profile=false;
assert(write_cash() && profile_data.find("500")!=profile_data.npos && profile_data.find("stock")!=profile_data.npos &&
       profile_data.find("320.25")!=profile_data.npos && durable(SM_PROFILE,key)==expected-4);
sm::close();
open({legacy});
assert(balance==expected-4);
uint32_t scope{};
assert(sm::runtime.wallet_scope(sm::ctx.session,&scope)==SM_OK && scope==SM_PROFILE);
sm::close();
open({"cash_control:1:global"});
assert(balance==500 && active()==CC_CASH_UNMANAGED && !slot);
sm::close();
if (world_action) {
    // A native wallet can outlive a discarded New. No checkpoint means no paid fleet trade.
    open({},false,true,true,"");
    assert(active()==CC_CASH_UNMANAGED && !action(3) && !action(4) && balance==500);
    writer_ok=false;
    assert(save(true,"failed-autosave.save").empty());
    writer_ok=true;
    assert(!action(3) && !action(4) && balance==500);
    sm::close();
    open({},false,true,true,"");
    assert(!action(4) && balance==500);
    sm::close();
    // A shared vehicle can outlive a discarded wallet. Test New and Host New
    // with the same personal fleet, including a refused first write and retry.
    for (bool host : {false,true}) {
        open({},false,true,false,"");
        assert(active()==CC_CASH_UNMANAGED && balance==500 && action(9) && action(4)==1);
        const auto original=save(false,"personal.save");
        sm::close();
        world[online_offset]=world[0x15B39]=host;
        open({},false,true,false,"1000");
        assert(sm::ctx.role==uint32_t(host?SM_HOST:SM_SOLO) && active()==CC_CASH_ACTIVE && !sm::ctx.checkpoint[0]);
        assert(sm::runtime.wallet_scope("stale",&scope)==SM_UNAVAILABLE);
        assert(sm::runtime.wallet_scope(sm::ctx.session,&scope)==SM_OK && scope==SM_PLAYTHROUGH);
        // Bypass the shop checks. A valid trade must be refused before the
        // manager creates a journal entry or tries to invoke a payment.
        char op[SM_ID_CAPACITY]{};
        assert(sm::api.generate_id(op)==SM_OK);
        const auto trade=std::string("trade.")+op;
        SMRecord change{"paid_vehicles",trade.c_str(),SM_PROFILE,2,0,"hauler:7500",11};
        SMTransaction tx{sizeof tx,sm::ctx.session,op,"paid_vehicles",&change,1};
        assert(sm::api.commit(&tx)==SM_UNAVAILABLE && sm::ctx.ready);
        assert(sm::Store(current.profile).sql("SELECT status FROM journal WHERE id=?",{op}).empty());
        const auto unchanged=[&] {
            assert(action(4)==1 && !action(6) && action(10) && !action(3));
            assert(action(4)==1 && balance==1000 && durable(SM_PLAYTHROUGH,"balance")==1000);
        };
        unchanged();
        writer_ok=false;
        assert(save(host,"failed-wallet.save").empty());
        writer_ok=true;
        unchanged();
        sm::close();
        open(original);
        assert(action(4)==1 && balance==500);
        sm::close();
        open({},false,true,false,"1000");
        unchanged();
        const auto saved=save(host,"wallet-retry.save");
        assert(action(6) && !action(4) && balance==1075 && durable(SM_PLAYTHROUGH,"balance")==1075);
        sm::close();
        open(saved);
        assert(!action(4) && !action(6) && balance==1075);
        sm::close();
        world[online_offset]=world[0x15B39]=0;
        open(original);
        assert(!action(4) && balance==500);
        sm::close();
    }
    std::puts("Shared fleet protected across solo and hosted isolated wallet failures, retries and reloads.");
}
std::puts("Cash import, mission reward replay, profile protection, writer retry and older checkpoint passed.");

world[online_offset]=world[0x15B39]=1;
open({},false,true,true,"630.25");
assert(sm::ctx.role==SM_HOST && active()==CC_CASH_ACTIVE && balance==630.25);
// The retail shop initializes starters on a native world tick. Only the
// station fixture supplies that tick. Use a resumed site in the DLL smoke test.
if (!world_action) {
    sm::close();
    open(before);
    assert(active()==CC_CASH_ACTIVE && balance==expected-4);
}
const auto hosted=save(true,"host-wallet.save");
if (world_action) {
    assert(action(3) && action(4)==1 && balance==530.25 && durable(SM_PLAYTHROUGH,"balance")==530.25);
}
const double host_cash=balance;
sm::close();
open({},false,true,true,"55");
assert(balance==55 && (!world_action || (!action(3) && !action(4) && balance==55)));
sm::close();
world[0x15B39]=0;
open(hosted);
assert(sm::ctx.role==SM_GUEST && sm::live.records.empty() && active()==CC_CASH_UNMANAGED && !slot && balance==500);
assert(sm::runtime.wallet_scope(sm::ctx.session,&scope)==SM_OK && scope==SM_PROFILE);
assert(sm::read("cash_control",SM_PROFILE,key.c_str(),
       [](const SMRecord*,void*) -> int32_t {return SM_OK;},nullptr)!=SM_OK);
if (world_action) {
    assert(!action(4) && action(3) && balance==400 && action(6) && balance==475);
    assert(write_cash() && profile_data.find("475")!=profile_data.npos);
}
sm::close();
world[0x15B39]=1;
open(hosted);
assert(balance==host_cash && active()==CC_CASH_ACTIVE);
if (world_action) assert(action(4)==1 && action(6) && balance==563.25 && durable(SM_PLAYTHROUGH,"balance")==balance);
balance-=2.25;
frame(site);
const double later=balance;
const auto host_durable=[&] {return world_action?durable(SM_PLAYTHROUGH,"balance"):durable(SM_PROFILE,key);};
assert(host_durable()==later);
world[0x15B39]=0;
assert(active()==CC_CASH_UNAVAILABLE && !write_cash() && (!world_action || !action(3)));
frame(site);
assert(!sm::ctx.ready);
sm::close();
world[online_offset]=0;
open(hosted);
assert(balance==later && active()==CC_CASH_ACTIVE);
const std::string owner=sm::owner(SM_PLAYTHROUGH);
sm::close();
std::puts("Host New, private guest credits, late role change, offline resume and live wallet persistence passed.");

// Older native global writes could omit the wallet table entirely.
std::ofstream(file_name) << "start = 1\ncredits = 500\n";
const std::string from_backup(32,'b');
const std::string backup_row="cash_control:1:"+from_backup+":10";
std::ofstream(current.profile/"player/cash-control-balances.toml")
    << "version = 1\n[balances]\n'save/" << from_backup << "' = 80.5\n";
open({backup_row});
assert(balance==80.5 && active()==CC_CASH_ACTIVE);
balance=110.5;
frame(site);
sm::close();
open({backup_row});
assert(balance==110.5);
sm::close();
if (world_action) {
    std::ofstream(current.map.parent_path()/"Quarry.dynamic-missions.toml") <<
        "format = 1\ndynamic_mission_ids = [10]\n[requirements.10]\nvehicle_categories = []\n"
        "[mission_cash_penalties.10]\nabandon = 12\n"
        "[mission_vehicles.10]\nmodel = 'dozer'\nspawn = true\ngrant_access = true\nx = 48.0\nz = 88.0\nyaw = 90.0\n";
    static uint8_t completed{};
    *reinterpret_cast<NativeRange*>(world+0x2408)={reinterpret_cast<uintptr_t>(&completed),1,1};
    const auto step=[&] {
        ++*reinterpret_cast<uint32_t*>(world+0x174BC);
        mission_frame(site);
        frame(site);
    };
    const auto* v2=reinterpret_cast<const DMMissionApiV2*>(jobs);
    for(int attempt=1;attempt<=2;++attempt) {
        open({backup_row,"dynamic_missions:2:decisions","dynamic_missions:2:10:unlocked"});
        assert(status()==DM_OFFER_PENDING && balance==110.5);
        assert(jobs->decide_offer(site,10,DM_OFFER_ACCEPTED)==DM_RESULT_OK);
        step();
        assert(action(1)==attempt && action(2)==(attempt==2) && !action(8));
        assert(v2->abandon_offer(site,10)==DM_RESULT_OK);
        assert(v2->abandon_offer(site,10)==DM_RESULT_OK);
        Sleep(550);
        step();
        assert(balance==(attempt==1?110.5:98.5) && !action(2) && !action(8));
        sm::close();
    }
    open({backup_row});
    assert(balance==98.5);
    sm::close();
    std::puts("Backup imported once, refused delivery canceled free, delivered loan charged one abandonment fee.");
}
// A second session writes a newer revision before a trade. The protected
// slot must not be charged and the stale writer must not replace the money.
if (world_action) {
    open({backup_row});
    assert(balance==98.5 && !action(4));
    balance=120;
    frame(site);
    sm::Store(current.profile).sql("UPDATE records SET revision=revision+1 WHERE module='cash_control' AND owner=?",
                                   {sm::owner(SM_PROFILE)});
    assert(!action(3) && balance==120);
    balance=125;
    assert(!write_cash());
    frame(site);
    assert(!sm::ctx.ready);
    sm::close();
    open({backup_row});
    assert(balance==120 && !action(4));
    sm::close();
}
open({legacy,legacy});
assert(!sm::ctx.ready && active()==CC_CASH_UNAVAILABLE && !collect<0>(site,0,0));
sm::close();
open({"cash_control:1:garbage"});
assert(!sm::ctx.ready && active()==CC_CASH_UNAVAILABLE);
sm::close();
if (world_action) sm::Store(current.profile).sql("DELETE FROM records WHERE module='cash_control' AND owner=?",{owner});
else sm::Store(current.profile).sql("DELETE FROM records WHERE module='cash_control' AND k=?",{key});
open(hosted);
assert(!sm::ctx.ready && !balance && active()==CC_CASH_UNAVAILABLE && !write_cash() &&
       sm::recover()!=SM_OK && !collect<1>(site,0,0));
sm::close();
open({backup_row});
const auto unaffected=save(false,"independent.save");
const double independent_balance=balance;
sm::close();
open({legacy,"dynamic_missions:2:decisions","dynamic_missions:2:10:accepted"});
const auto affected=save(false,"interrupted.save");
ambiguous=true;
pay(site,0);
assert(!sm::ctx.ready && payments==2 && sm::recover()==SM_RECOVERY && !write_cash());
sm::close();
// A 0.1.6 profile has only journal and changes for pending transactions.
sm::Store(current.profile).sql("DROP TABLE effect_scope");
open(unaffected);
if (!sm::ctx.ready) {std::fprintf(stderr,"Independent career blocked: %s\n",sm::reason.c_str());return 1;}
assert(active()==CC_CASH_ACTIVE && balance==independent_balance);
balance+=3;
const auto updated=save(true,"independent.save");
sm::close();
open(updated);
assert(sm::ctx.ready && balance==independent_balance+3 && write_cash());
sm::close();
open(affected);
assert(!sm::ctx.ready && !write_cash() && payments==2 && sm::reason.find("interrupted.save")!=std::string::npos);
sm::close();
open({legacy}); // Different playthrough, same imported wallet.
assert(!sm::ctx.ready && !write_cash() && payments==2);
sm::close();
open({"cash_control:1:global","dynamic_missions:2:decisions","dynamic_missions:2:10:accepted"});
assert(sm::ctx.ready && balance==(world_action?475:500)); // Guest trades share this local global account.
pay(site,0);
assert(!sm::ctx.ready && payments==3);
sm::close();
sm::Store(current.profile).sql("DELETE FROM effect_scope");
open({"cash_control:1:global"});
assert(!sm::ctx.ready && !write_cash());
sm::close();
world[online_offset]=1;
open(updated);
assert(!sm::ctx.ready && !write_cash()); // Guests use native credits.
sm::close();
world[online_offset]=0;
open(updated);
assert(sm::ctx.ready && balance==independent_balance+3);
sm::close();
if (world_action) {
    std::ofstream(current.map.parent_path()/"Quarry.dynamic-missions.toml") <<
        "format = 1\ndynamic_mission_ids = [10]\n[requirements.10]\nvehicle_categories = []\n";
    open({},false,true,true,"440");
    assert(sm::ctx.ready && balance==440);
    // Put the accepted job from the imported fixture onto the fresh wallet.
    sm::Decoder isolated_data,accepted_data;
    for(const auto& row:save(false,"isolated.save")) isolated_data.take(row);
    for(const auto& row:affected) accepted_data.take(row);
    auto seeded=isolated_data.finish();
    seeded.records.at({"dynamic_missions","state"})=accepted_data.finish().records.at({"dynamic_missions","state"});
    const auto isolated=seeded.encode();
    sm::close();
    open(isolated);
    assert(sm::ctx.ready && balance==440 && status()==DM_OFFER_ACCEPTED);
    pay(site,0);
    assert(!sm::ctx.ready && payments==4 && !write_cash());
    sm::close();
    open(isolated);
    assert(!sm::ctx.ready && payments==4 && !write_cash());
    sm::close();
    open({},false,true,true,"700");
    assert(sm::ctx.ready && !action(3) && !action(4) && balance==700);
    const auto fresh=save(false,"fresh.save");
    assert(action(3) && balance==600);
    sm::close();
    open(fresh);
    assert(sm::ctx.ready && balance==600 && action(4)==1 && payments==4);
    sm::close();
}
assert(sm::Store(current.profile).sql("SELECT id FROM journal WHERE status='prepared'").size()==(world_action?3:2));
std::puts("Interrupted payments isolated across imported, native, guest and new career wallets without replay.");
std::puts("Duplicate, corrupt, missing and unconfirmed wallet operations blocked.");
// Reimport the original instead of the managed checkpoint. Both conversions
// must see the same task receipt even when they save to different slots.
ambiguous=false;
const int prior_payments=payments;
const std::vector<std::string> original_job{
    "cash_control:1:"+std::string(32,'9')+":200",
    "dynamic_missions:2:decisions","dynamic_missions:2:10:accepted"};
open(original_job);
assert(sm::ctx.ready && balance==200 && status()==DM_OFFER_ACCEPTED);
const std::string imported_play=sm::ctx.playthrough;
const auto first_conversion=save(false,"first-conversion.save");
pay(site,0);
assert(payments==prior_payments+1 && balance==225.50);
sm::close();
open(original_job);
assert(sm::ctx.ready && balance==225.50 && status()==DM_OFFER_ACCEPTED);
const auto next_conversion=save(true,"next-conversion.save");
pay(site,0);
std::printf("Legacy repeat: same playthrough %d, payments %d, balance %.2f\n",
            int(imported_play==sm::ctx.playthrough),payments-prior_payments,balance);
std::fflush(stdout);
assert(imported_play==sm::ctx.playthrough && payments==prior_payments+1 && balance==225.50);
sm::close();
for(const auto& rows:{first_conversion,next_conversion}) {
    open(rows);
    assert(sm::ctx.ready && imported_play==sm::ctx.playthrough);
    pay(site,0);
    assert(payments==prior_payments+1 && balance==225.50);
    sm::close();
}
source_path=current.profile/"saves"/"renamed-copy.save";
world[online_offset]=world[0x15B39]=1;
open(original_job);
assert(sm::ctx.role==SM_HOST && imported_play==sm::ctx.playthrough && balance==225.50);
sm::close();
world[online_offset]=world[0x15B39]=0;
open(original_job);
pay(site,0);
assert(imported_play==sm::ctx.playthrough && payments==prior_payments+1 && balance==225.50);
sm::close();
// Same map, wallet, filename, and provider rows but a different terrain.
// A payment made before the first successful conversion still needs protection.
terrain="terrain B";
open(original_job);
const std::string independent_play=sm::ctx.playthrough;
assert(sm::ctx.ready && independent_play!=imported_play && balance==225.50);
pay(site,0);
assert(payments==prior_payments+2 && balance==251);
writer_ok=false;
assert(save(false,"refused-conversion.save").empty());
writer_ok=true;
sm::close();
open(original_job);
assert(sm::ctx.ready && independent_play==sm::ctx.playthrough && !sm::ctx.checkpoint[0]);
pay(site,0);
assert(payments==prior_payments+2 && balance==251);
sm::close();
std::puts("Renamed legacy copy, host, independent terrain and failed conversion passed.");
session=nullptr;
