#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include "../package/save_manager/save_manager_api.h"
#include "../package/save_manager/linked_saves_api.h"
#include "../package/save_manager/new_save_api.h"
namespace fs=std::filesystem;
int wmain(int argc,wchar_t** argv) {
    const bool reject=argc>1&&!wcscmp(argv[1],L"reject");
    const auto exe=argc>2 ? argv[2]:LR"(E:\SteamLibrary\steamapps\common\Dirt Town\dirttown.exe)";
    auto game=CreateFileW(exe,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    assert(game!=INVALID_HANDLE_VALUE);
    auto mapping=CreateFileMappingW(game,nullptr,PAGE_READONLY|SEC_IMAGE_NO_EXECUTE,0,0,nullptr);
    assert(mapping);
    auto image=static_cast<uint8_t*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,0));
    assert(image);
    auto runtime=LoadLibraryW(fs::absolute("build/probe/version.dll").c_str());
    assert(runtime);
    auto setup=reinterpret_cast<void(*)(uint8_t*,bool)>(GetProcAddress(runtime,"Configure"));
    assert(setup);setup(image,reject);
    auto manager=LoadLibraryW(fs::absolute("package/save_manager/save_manager.dll").c_str());
    assert(manager);
    auto get=reinterpret_cast<SMGetApiFn>(GetProcAddress(manager,"SMGetApi"));
    auto ls=reinterpret_cast<LSGetApiFn>(GetProcAddress(manager,"LSGetApi"));
    auto dt=reinterpret_cast<DTGetNewSaveRuntimeFn>(GetProcAddress(manager,"DTGetNewSaveRuntime"));
    assert(get&&ls&&dt&&!get(0)&&!get(2)&&!ls(2)&&!dt(2));
    reinterpret_cast<void(*)()>(GetProcAddress(runtime,"Verify"))();
    if(reject) {
        assert(!get(1)&&!ls(1)&&!dt(1));
        puts("Frame rejection disables all three interfaces.");
        return 0;
    }
    auto api=get(1);
    assert(api&&api->size==sizeof(SMApiWithWallet)&&!ls(1)&&dt(1));
    assert(reinterpret_cast<const SMApiWithSite*>(api)->fail_site);
    const auto scope=reinterpret_cast<const SMApiWithWallet*>(api)->wallet_scope;
    uint32_t account{};
    assert(scope && scope("closed",&account)==SM_UNAVAILABLE);
    auto example=LoadLibraryW(fs::absolute("build/probe/example.dll").c_str());
    assert(example);
    auto add=reinterpret_cast<int32_t(*)(const SMApi*)>(GetProcAddress(example,"RegisterExample"));
    assert(add&&add(api)==SM_OK&&add(api)==SM_CONFLICT);
    puts("Shipping DLL startup, 13 unique native hooks, public interfaces and independent provider passed.");
}
