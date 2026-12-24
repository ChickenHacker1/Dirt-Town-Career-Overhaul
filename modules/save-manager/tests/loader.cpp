// Startup-only fixture. The game is mapped as data and never executed.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <modloader.h>
#include <cassert>
#include <cstring>
#include <set>
namespace {
MLApi api{};
std::set<uint32_t> hooks;
unsigned frames;
bool reject;
int hook(const char* name,uint32_t site,uint32_t target,void* callback,void** out) {
    assert(!strcmp(name,"save_manager")&&callback&&out);
    assert(hooks.insert(site).second);
    int32_t rel=0;
    std::memcpy(&rel,api.game+site+1,4);
    assert(api.game[site]==0xe8&&site+5+rel==target);
    *out=api.game+target;
    return 1;
}
int subscribe(const char* name,int event,void* handler) {
    assert(!strcmp(name,"save_manager")&&event==ML_FRAME&&handler);
    ++frames;
    return !reject;
}
}
extern "C" __declspec(dllexport) const MLApi* ModLoaderApi(int version) {
    return version==ML_API_VERSION?&api:nullptr;
}
extern "C" __declspec(dllexport) void Configure(uint8_t* image,bool fail) {
    reject=fail;
    api.version=ML_API_VERSION;
    api.game=image;
    api.game_id="8bc760ee0dcf";
    api.engine=1;
    api.HookCall=hook;api.Subscribe=subscribe;
}
extern "C" __declspec(dllexport) void Verify() {
    assert(frames==1);
    for(auto rva:{0x99206C,0x99878A,0x96A039,0x96A478,0xFD1281,0x10E0365,0x10E0A73,0x50F788,0x93F0A7})
        assert(hooks.count(rva)==1);
    assert(hooks.size()==(reject?9:13));
}
