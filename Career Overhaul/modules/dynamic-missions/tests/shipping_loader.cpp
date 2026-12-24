#include <modloader.h>

namespace {
const MLApi* fixture_api;
}

extern "C" __declspec(dllexport) void DTBindFixtureApi(const MLApi* api) {
    fixture_api = api;
}

extern "C" __declspec(dllexport) const MLApi* ModLoaderApi(int version) {
    // Match the loader's minimum requested version negotiation (including MLBind's v1 retry).
    return fixture_api && version >= 1 && version <= fixture_api->version ? fixture_api : nullptr;
}
