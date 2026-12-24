// Example provider. Call RegisterExample from the consumer's initialization
// once the Save Manager runtime is available. No dependency on its implementation.
#include "../package/save_manager/save_manager_api.h"
#include <cstring>
namespace {
uint32_t tasks=0;
int32_t validate(const SMRecord* r,void*) {
    return r && !std::strcmp(r->key,"tasks") && r->length==sizeof(tasks) ? SM_OK : SM_INVALID;
}
int32_t restore(const SMRecord* r,void*) {
    if(validate(r,nullptr)!=SM_OK) return SM_INVALID;
    std::memcpy(&tasks,r->bytes,sizeof(tasks));
    return SM_OK;
}
int32_t collect(const SMContext*,SMVisitor emit,void* sink,void*) {
    const SMRecord item{"example","tasks",SM_CHECKPOINT,1,0,&tasks,sizeof(tasks)};
    return emit(&item,sink);
}
void observe(uint32_t event,const SMContext*,const char*,void*) {
    if(event==SM_LAUNCH_REQUESTED) tasks=0;
}
}
extern "C" __declspec(dllexport) int32_t RegisterExample(const SMApi* api) {
    static const SMProvider provider{sizeof(SMProvider),SM_API_VERSION,"example","0.1.1",1,1u<<SM_CHECKPOINT,
        nullptr,validate,restore,collect,nullptr,observe,nullptr};
    if(!api||api->size<sizeof(SMApi)||api->version!=1||!api->register_provider) return SM_UNAVAILABLE;
    return api->register_provider(&provider);
}
