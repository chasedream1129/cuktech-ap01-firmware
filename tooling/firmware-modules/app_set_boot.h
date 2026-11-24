#pragma once
#include "app_manifest.h"
#include "app_boot.h"
struct Ap01AppSetPort {
    Ap01ManifestPackages packages;
    bool (*maintenance_ready)(void *);
    // Resident owner supplies a distinct loader/API/context for each ID. All
    // objects and images survive this boot even on failure; no unload callback.
    bool (*prepare)(void *,const Ap01ManifestEntry &,Ap01AppBoot *&,
                    const Ap01PlatformApi *&,void *&);
};
enum class Ap01AppSetResult {Waiting,Started,Invalid,Manifest,Identity,Packages,Prepare,Start,AlreadyAttempted};
// UI executor owns this object; file contents immutable for the whole attempt.
class Ap01AppSetBoot {
    Ap01AppSetPort port;
    Ap01Manifest manifest{};
    Ap01AppBoot *loaders[AP01_MANIFEST_APPS]{};
    bool attempted=false,ready=false,dispatching=false;
    uint32_t started=0,failed=UINT32_MAX;
    Ap01ManifestError error=Ap01ManifestError::Ok;
public:
    explicit Ap01AppSetBoot(const Ap01AppSetPort &p):port(p){}
    Ap01AppSetBoot(const Ap01AppSetBoot &)=delete;
    Ap01AppSetBoot &operator=(const Ap01AppSetBoot &)=delete;
    Ap01AppSetResult boot(const AppPackageReader &,const uint8_t expected[32],const Ap01ManifestLimits &);
    int32_t event(uint32_t,const void *,uint32_t);
    int32_t health();
    int32_t health(int32_t values[AP01_MANIFEST_APPS]);
    uint32_t startedCount()const{return started;}
    uint32_t failedIndex()const{return failed;}
    Ap01ManifestError validationError()const{return error;}
    const Ap01Manifest &selection()const{return manifest;}
};
