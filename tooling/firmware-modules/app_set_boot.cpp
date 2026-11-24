#include "app_set_boot.h"
#include <string.h>
using R=Ap01AppSetResult;
R Ap01AppSetBoot::boot(const AppPackageReader &reader,const uint8_t expected[32],const Ap01ManifestLimits &limits){
    if(attempted)return R::AlreadyAttempted;
    if(!expected||!port.maintenance_ready||!port.prepare||!port.packages.open||!port.packages.close)return R::Invalid;
    if(!port.maintenance_ready(port.packages.context))return R::Waiting;
    attempted=true;
    error=ap01ReadManifest(reader,limits,manifest);if(error!=Ap01ManifestError::Ok)return R::Manifest;
    if(memcmp(expected,manifest.digest,32))return R::Identity;
    error=ap01CheckManifestPackages(manifest,port.packages);if(error!=Ap01ManifestError::Ok)return R::Packages;
    for(uint32_t order=0;order<manifest.count;++order){
        uint32_t i=manifest.order[order];const auto &entry=manifest.entries[i];failed=i;
        const Ap01PlatformApi *api=nullptr;void *context=nullptr;
        if(!port.prepare(port.packages.context,entry,loaders[i],api,context)||!loaders[i]||!api||!context)return R::Prepare;
        for(uint32_t j=0;j<order;++j)if(loaders[manifest.order[j]]==loaders[i])return R::Prepare;
        AppPackageReader package{};uint32_t version=0;
        if(!port.packages.open(port.packages.context,entry,package,version))return R::Packages;
        uint64_t memory=uint64_t(entry.image_bytes)+entry.heap_bytes+entry.stack_bytes;
        // Preflight already checked this sum fits APP_PACKAGE's uint32 limit.
        AppPackageLimits budget{entry.package_bytes,uint32_t(memory),entry.heap_bytes,entry.stack_bytes,
                          version,entry.capabilities,entry.id,3};
        auto result=loaders[i]->boot(package,budget,entry.digest,*api,context);
        port.packages.close(port.packages.context,package);
        if(result!=Ap01BootResult::Started)return R::Start;
        ++started;
    }
    failed=UINT32_MAX;ready=true;return R::Started;
}
int32_t Ap01AppSetBoot::event(uint32_t kind,const void *payload,uint32_t bytes){
    if(!ready||dispatching)return AP01_APP_INVALID;
    dispatching=true;int32_t result=AP01_APP_OK;
    for(uint32_t n=0;n<manifest.count;++n){auto r=loaders[manifest.order[n]]->event(kind,payload,bytes);
        if(r<0)result=r;else if(r!=AP01_APP_OK&&result==AP01_APP_OK)result=AP01_APP_PENDING;}
    dispatching=false;return result;
}
int32_t Ap01AppSetBoot::health(){
    return health(nullptr);
}
int32_t Ap01AppSetBoot::health(int32_t *values){
    if(!ready)return AP01_APP_FAILED;
    if(dispatching)return AP01_APP_PENDING;
    dispatching=true;int32_t result=AP01_APP_OK;
    for(uint32_t n=0;n<manifest.count;++n){auto r=loaders[manifest.order[n]]->health();
        if(values)values[manifest.order[n]]=r;
        if(r<0)result=r;else if(r!=AP01_APP_OK&&result==AP01_APP_OK)result=AP01_APP_PENDING;}
    dispatching=false;return result;
}
