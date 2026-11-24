#pragma once
#include "native_app_platform.h"
#include "app_set_boot.h"

// Whole-boot owner. Call boot on the UI executor, with immutable package storage.
// Backend reservations and all contexts survive partial failure until reboot.
class Ap01NativeAppSet {
    Ap01NativeAppShared resident;
    Ap01ManifestPackages packages;
    Ap01BootPort backend;
    std::unique_ptr<Ap01NativeAppPlatform> contexts[AP01_MANIFEST_APPS];
    uint32_t count=0;
    std::atomic<bool> started{false};
    Ap01AppSetBoot loader;
    static bool open(void *,const Ap01ManifestEntry &,AppPackageReader &,uint32_t &);
    static void close(void *,AppPackageReader &);
    static bool ready(void *);
    static bool prepare(void *,const Ap01ManifestEntry &,Ap01AppBoot *&,
                        const Ap01PlatformApi *&,void *&);
public:
    Ap01NativeAppSet(uint64_t,const Ap01ManifestPackages &,const Ap01BootPort &);
    Ap01NativeAppShared &shared(){return resident;}
    Ap01AppSetBoot &execution(){return loader;}
    Ap01AppSetResult boot(const AppPackageReader &reader,const uint8_t digest[32],const Ap01ManifestLimits &limits){
        auto result=loader.boot(reader,digest,limits);
        if(result==Ap01AppSetResult::Started)started.store(true,std::memory_order_release);
        return result;
    }
    // Platform transaction worker only. Open only after durable approval.
    // Revoke always closes admission; false means existing mutations still run.
    bool writes(bool allow){return (!allow||started.load(std::memory_order_acquire))&&resident.writes(allow);}
    bool writesDrained()const{return resident.writesDrained();}
};
