#pragma once
#include "app_package.h"
#include "app_platform_api.h"

struct Ap01AppEntries {Ap01AppStart start=nullptr;Ap01AppEvent event=nullptr;Ap01AppHealth health=nullptr;};
struct Ap01BootMemory {uint8_t *bytes=nullptr;uint32_t capacity=0,base=0;};
// Resident/model execution backend. reserve accounts for image/heap/task stack
// and maintenance reserve. publish synchronizes caches and resolves exactly
// the three image entry offsets, without invoking them. No release/unload API.
struct Ap01BootPort {
    void *context;
    bool (*maintenance_ready)(void *);
    bool (*reserve)(void *,const AppPackageView &,Ap01BootMemory &);
    bool (*publish)(void *,const Ap01BootMemory &,const AppPackageView &,Ap01AppEntries &);
};
enum class Ap01BootResult {Waiting,Started,Invalid,Package,Identity,Memory,Publish,Failed,AlreadyAttempted};
// UI-executor owned, one attempt per boot. Any reserved image is retained even
// on failure. Hardware executable-memory policy is exclusively in the backend.
class Ap01AppBoot {
    Ap01BootPort port;
    Ap01BootMemory memory{};
    AppPackageView view{};
    Ap01AppEntries entries{};
    void *instance=nullptr;
    bool attempted=false,reserved=false,started=false,dispatching=false;
public:
    explicit Ap01AppBoot(const Ap01BootPort &p):port(p){}
    Ap01AppBoot(const Ap01AppBoot &)=delete;
    Ap01AppBoot &operator=(const Ap01AppBoot &)=delete;
    Ap01BootResult boot(const AppPackageReader &,const AppPackageLimits &,const uint8_t digest[32],
                          const Ap01PlatformApi &,void *appContext);
    int32_t event(uint32_t,const void *,uint32_t);
    int32_t health();
    bool retained() const {return reserved;}
    bool entered() const {return started;}
    const AppPackageView &image() const {return view;}
};
