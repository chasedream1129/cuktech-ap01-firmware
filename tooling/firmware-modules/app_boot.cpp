#include "app_boot.h"
#include <string.h>
using Result=Ap01BootResult;
Result Ap01AppBoot::boot(const AppPackageReader &reader,const AppPackageLimits &limits,const uint8_t digest[32],
                         const Ap01PlatformApi &api,void *context){
    if(attempted)return Result::AlreadyAttempted;
    if(!digest||!context||limits.abi_major!=3||api.abi_major!=3||api.struct_bytes<offsetof(Ap01PlatformApi,write_scope)||
       api.reserved||!port.maintenance_ready||!port.reserve||!port.publish)return Result::Invalid;
    if(!port.maintenance_ready(port.context))return Result::Waiting;
    attempted=true;
    auto available=limits;available.services&=api.capabilities;
    if(appPackageValidate(reader,available,view)!=AppPackageError::Ok)return Result::Package;
    if(memcmp(digest,view.digest,32))return Result::Identity;
    if(!port.reserve(port.context,view,memory))return Result::Memory;
    reserved=true;
    if(appPackageLoad(reader,available,memory.bytes,memory.capacity,memory.base,view)!=AppPackageError::Ok)return Result::Package;
    if(memcmp(digest,view.digest,32))return Result::Identity;
    if(!port.publish(port.context,memory,view,entries)||!entries.start||!entries.event||!entries.health)return Result::Publish;
    dispatching=true;
    int32_t result=entries.start(&api,context,&instance);
    dispatching=false;
    started=result==AP01_APP_OK&&instance;
    return started?Result::Started:Result::Failed;
}
int32_t Ap01AppBoot::event(uint32_t kind,const void *payload,uint32_t bytes){
    if(!started||dispatching)return AP01_APP_INVALID;
    dispatching=true;int32_t result=entries.event(instance,kind,payload,bytes);dispatching=false;
    return result;
}
int32_t Ap01AppBoot::health(){
    if(!started)return AP01_APP_FAILED;
    if(dispatching)return AP01_APP_PENDING;
    dispatching=true;int32_t result=entries.health(instance);dispatching=false;return result;
}
