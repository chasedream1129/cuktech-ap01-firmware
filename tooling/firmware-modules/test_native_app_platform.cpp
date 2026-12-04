#include "native_rom_addresses.h"
#include "native_app_platform.h"
#include "model_platform.h"
#include "native_integrity.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
using R=Ap01BootResult;
static unsigned scenario,starts;
static ap01_screen_slot slots[8];static ap01_page pages[8];
static void poll(void *,uint32_t){}
static void tick(void *){}
static void event(void *,void *){}
static void *worker(void *){return nullptr;}
static int32_t principal(void *,const char *,char out[65]){strcpy(out,"bound-principal");return 1;}
static int32_t pairing(void *,const Ap01AppHttpRequest *,uint64_t,Ap01Reply emit,void *context){
    char body[]="{\"paired\":true}";
    int32_t result=emit(context,200,(const uint8_t *)body,sizeof(body)-1);
    memset(body,'x',sizeof(body)); // The platform must already own a copy.
    if(scenario==9)emit(context,200,nullptr,0);
    return result;
}
static int32_t online(void *){return 1;}
static int32_t start(const Ap01PlatformApi *api,void *context,void **out){
    ++starts;assert(ap01Model.maintenanceStarts==1&&ap01Model.listening);
    assert(api->abi_version==3&&api->capabilities==127&&api->rom_bytes==0x700000);
    assert(api->ui.attach(context,context,slots,pages,8,poll,tick,event)==0);
    assert(api->ui.host->apps==api->ui.app&&api->ui.host->app_count==1&&api->ui.app->capacity==8);
    assert(!strcmp(api->ui.app->app_id,"codex_status")&&ap01Model.mounts==1);
    assert(api->ui.attach(context,context,slots,pages,8,poll,tick,event)!=0);
    assert(api->writes_allowed(context)==0);
    auto *memory=(uint8_t *)api->allocate(context,64);assert(memory);
    memset(memory,0x5a,64);auto *larger=(uint8_t *)api->reallocate(context,memory,128);assert(larger);
    for(unsigned i=0;i<64;++i)assert(larger[i]==0x5a);
    assert(!api->allocate(context,2u<<20)&&!api->reallocate(context,larger,UINT32_MAX));
    assert(larger[0]==0x5a);api->release(context,larger);
    assert(((Ap01NativeAppPlatform *)context)->usedHeap()==0);
    assert(api->task_start(context,"business",worker,32768,context)==0);
    assert(api->task_start(context,"discovery",worker,8192,context)==0);
    assert(api->task_start(context,"over-budget",worker,256,context)!=0&&ap01Model.taskCount==2);
    Ap01AppBinding binding{context,principal,pairing,online};
    assert(api->bind(context,&binding)==0&&api->bind(context,&binding)!=0);
    if(scenario==1){
        auto &net=api->network;
        int listener=net.listen(net.context,18081,0);
        ap01Model.httpQueued=true;
        assert(listener>0&&net.accept(net.context,listener)>0&&ap01Model.httpActive);
        return AP01_APP_FAILED;
    }
    *out=context;return AP01_APP_OK;
}
static int32_t grantStart(const Ap01PlatformApi *api,void *context,void **out){
    ++starts;*out=context;
    const bool peer=scenario==11;
    assert(!strcmp(api->private_root,peer?"/resource/apps/z_probe":"/resource/codex-status"));
    assert(api->files.prepare(api->files.context,peer?"/resource/codex-status":"/resource/apps/z_probe")<0);
    assert(api->ui.attach(context,context,slots,pages,8,poll,tick,event)!=0);
    assert(api->ui.attach(context,context,slots,pages,1,poll,tick,event)==0);
    assert(!strcmp(api->ui.app->app_id,peer?"z_probe":"codex_status"));
    assert(api->task_start(context,"one",worker,256,context)==(peer?-1:0));
    assert(api->task_start(context,"over-count",worker,256,context)!=0);
    assert(api->network.listen(api->network.context,18080,0)<0);
    assert(api->network.listen(api->network.context,peer?18081:18082,0)<0);
    if(peer)assert(api->network.listen(api->network.context,8767,1)<0);
    if(!peer){
        auto &net=api->network;int fd=net.listen(net.context,18081,0);assert(fd>0);
        uint64_t before=ap01Model.now;ap01Model.clockFailed=true;
        assert(net.wait(net.context,fd,1,before+10)==0&&ap01Model.now==before);
        ap01Model.clockFailed=false;
        assert(net.wait(net.context,fd,1,before+1)==0&&ap01Model.now==before+1);
        assert(!net.close(net.context,fd));
    }
    return AP01_APP_OK;
}
static int32_t appEvent(void *,uint32_t,const void *,uint32_t){return 0;}
static int32_t health(void *){return 0;}
struct Backend {
    std::vector<uint8_t> memory;unsigned reserves=0,publishes=0;
    static bool reserve(void *p,const AppPackageView &view,Ap01BootMemory &out){
        auto &s=*(Backend *)p;++s.reserves;assert(ap01Model.listening);
        if(scenario==3)return false;
        s.memory.assign(view.image_bytes+view.bss_bytes+16,0xa5);
        out={s.memory.data(),view.image_bytes+view.bss_bytes,0xa8000000};return true;
    }
    static bool publish(void *p,const Ap01BootMemory &memory,const AppPackageView &view,Ap01AppEntries &out){
        auto &s=*(Backend *)p;++s.publishes;
        for(unsigned i=view.image_bytes;i<memory.capacity;++i)assert(!memory.bytes[i]);
        for(unsigned i=memory.capacity;i<s.memory.size();++i)assert(s.memory[i]==0xa5);
        out={scenario>=10?grantStart:start,appEvent,health};return scenario!=2;
    }
    Ap01BootPort port(){return {this,nullptr,reserve,publish};}
};
static bool read(void *p,uint32_t at,uint8_t *out,uint32_t n){
    auto &data=*(std::vector<uint8_t> *)p;if(uint64_t(at)+n>data.size())return false;
    memcpy(out,data.data()+at,n);return true;
}
static const Ap01PlatformApi *sharedApi[2]{};
static ap01_screen_slot sharedSlots[2][1];static ap01_page sharedPages[2][1];
static unsigned sharedPolls[2]={},sharedTicks[2]={};
static unsigned sharedIndex(void *p){return p==sharedApi[0]?0:1;}
static void sharedPoll(void *p,uint32_t){++sharedPolls[sharedIndex(p)];}
static void sharedTick(void *p){auto *api=(const Ap01PlatformApi *)p;++sharedTicks[sharedIndex(p)];
    api->ui.poll(api->ui.host,100);api->ui.blocked(api->ui.host,0);}
static void sharedEvent(void *p,void *e){auto *api=(const Ap01PlatformApi *)p;
    api->ui.window->stock(e);api->ui.rotate(api->ui.host,1,100);}
static int preparePage(void *,ap01_screen_slot *,uint32_t){return AP01_ENTER_READY;}
static int32_t sharedStart(const Ap01PlatformApi *api,void *context,void **out){
    unsigned i=strstr(api->private_root,"z_probe")?1:0;sharedApi[i]=api;
    *out=(void *)api;
    assert(api->ui.attach(context,(void *)api,sharedSlots[i],sharedPages[i],1,sharedPoll,sharedTick,sharedEvent)==0);
    ap01_screen_desc page{1,sizeof(ap01_screen_desc),"page",nullptr,preparePage,nullptr,nullptr,nullptr,nullptr,1};
    assert(api->ui.screens->replace_screen_set(api->ui.app,api->ui.app->revision,&page,1)==0);
    if(i){Ap01AppBinding b{context,principal,pairing,online};assert(api->bind(context,&b)<0);}
    return 0;
}
struct SharedBackend:Backend {
    static bool publish(void *p,const Ap01BootMemory &m,const AppPackageView &v,Ap01AppEntries &out){
        bool okay=Backend::publish(p,m,v,out);out.start=sharedStart;return okay;}
    Ap01BootPort port(){return {this,nullptr,Backend::reserve,publish};}
};
int main(int argc,char **argv){
    assert(argc==2);std::ifstream f(argv[1],std::ios::binary);
    std::vector<uint8_t> original{std::istreambuf_iterator<char>(f),{}};assert(original.size()>256);
    for(scenario=0;scenario<10;++scenario){
        ap01Model={};starts=0;memset(slots,0,sizeof(slots));memset(pages,0,sizeof(pages));
        auto bytes=original;uint8_t digest[32];memcpy(digest,bytes.data()+192,32);
        if(scenario==4)bytes[24]=2;
        if(scenario==5)digest[0]^=1;
        if(scenario==8)bytes[256]^=1;
        Backend backend;Ap01NativeAppPlatform platform(7,backend.port());
        assert(platform.bindWindow(&platform,ap01ModelStock));
        AppPackageLimits limits{1u<<22,1u<<23,1u<<21,40960,scenario==6?0u:127u,"codex_status",3};
        AppPackageReader reader{&bytes,uint32_t(bytes.size()),read};
        assert(platform.boot(reader,limits,digest)==R::Waiting&&!backend.reserves&&!starts);
        assert(platform.startMaintenance()&&!platform.startMaintenance());
        auto &bridge=ap01Model.bridge;char identity[65]={};
        assert(bridge.principal(bridge.context,"token",identity)==0&&!bridge.online(bridge.context));
        Ap01HttpRequest q{};assert(bridge.pairing(bridge.context,q,100).status==503);
        R result;
        if(scenario==7||scenario==8){
            ap01Model.package=bytes.data();ap01Model.packageBytes=uint32_t(bytes.size());
            assert(platform.stageFile("/resource/app-current.apx",limits));
            assert(!platform.stageFile("/resource/app-current.apx",limits));
            Ap01NativeAppPlatform::poll(&platform);result=platform.result();
            assert(ap01Model.packageCloses==1&&!ap01Model.packageOpen);
        }else result=platform.boot(reader,limits,digest);
        R expected=scenario==1?R::Failed:scenario==2?R::Publish:scenario==3?R::Memory:
                   scenario==4||scenario==6||scenario==8?R::Package:scenario==5?R::Identity:R::Started;
        assert(result==expected);
        if(result==R::Failed){
            auto &net=platform.table().network;
            assert(!ap01Model.httpActive&&ap01Model.httpCloses==1);
            assert(net.listen(net.context,18081,0)==-1);
        }
        assert(platform.boot(reader,limits,digest)==R::AlreadyAttempted);
        bool reserved=scenario!=3&&scenario!=4&&scenario!=5&&scenario!=6&&scenario!=8;
        assert(platform.execution().retained()==reserved);
        if(starts){
            assert(platform.reservedStack()==40960&&platform.peakHeap()>=192);
            assert(bridge.principal(bridge.context,"token",identity)==1&&!strcmp(identity,"bound-principal"));
            auto reply=bridge.pairing(bridge.context,q,100);
            assert(reply.status==(scenario==9?503:200));
            if(scenario!=9)assert(!strcmp(reply.bytes.c_str(),"{\"paired\":true}"));
        }
        assert(platform.execution().health()==(result==R::Started?0:AP01_APP_FAILED));
    }
    for(scenario=10;scenario<16;++scenario){
        ap01Model={};starts=0;auto bytes=original;
        if(scenario==11){
            memset(bytes.data()+128,0,32);memcpy(bytes.data()+128,"z_probe",7);
            memset(bytes.data()+192,0,32);uint8_t hash[32];syncSha256(bytes.data(),bytes.size(),hash);memcpy(bytes.data()+192,hash,32);
        }
        AppPackageReader reader{&bytes,uint32_t(bytes.size()),read};
        AppPackageLimits limits{1u<<22,1u<<23,1u<<21,40960,127,nullptr,3};AppPackageView view{};
        assert(appPackageValidate(reader,limits,view)==AppPackageError::Ok);
        Ap01ManifestEntry grant{};memcpy(grant.id,view.app_id,32);memcpy(grant.digest,view.digest,32);
        grant.image_bytes=view.image_bytes+view.bss_bytes;grant.heap_bytes=view.heap_bytes;grant.stack_bytes=view.stack_bytes;
        grant.capabilities=127;grant.pages=1;grant.tasks=scenario==11?0:1;grant.tcp=scenario==11?18082:18081;
        if(scenario==12)--grant.heap_bytes;
        if(scenario==13)strcpy(grant.id,"../bad");
        if(scenario==14)grant.tcp=18080;
        if(scenario==15)strcpy(grant.id,"other");
        Backend backend;Ap01NativeAppPlatform platform(9,backend.port(),grant);
        assert(platform.bindWindow(&platform,ap01ModelStock)&&platform.startMaintenance());
        auto result=platform.boot(reader,limits,view.digest);
        if(scenario<12){assert(result==R::Started&&starts==1&&backend.reserves==1);}
        else {assert((result==R::Memory||result==R::Package||result==R::Invalid)&&!starts&&!backend.reserves);}
    }
    {
        ap01Model={};scenario=20;Ap01NativeAppShared resident(17,2);
        assert(resident.bindWindow((void *)1,ap01ModelStock)&&resident.startMaintenance());
        SharedBackend backends[2];std::unique_ptr<Ap01NativeAppPlatform> apps[2];
        for(unsigned i=0;i<2;++i){auto bytes=original;
            if(i){memset(bytes.data()+128,0,32);memcpy(bytes.data()+128,"z_probe",7);
                memset(bytes.data()+192,0,32);uint8_t hash[32];syncSha256(bytes.data(),bytes.size(),hash);memcpy(bytes.data()+192,hash,32);}
            AppPackageReader reader{&bytes,uint32_t(bytes.size()),read};
            AppPackageLimits limits{1u<<22,1u<<23,1u<<21,40960,127,nullptr,3};AppPackageView view{};
            assert(appPackageValidate(reader,limits,view)==AppPackageError::Ok);
            Ap01ManifestEntry grant{};memcpy(grant.id,view.app_id,32);memcpy(grant.digest,view.digest,32);
            grant.image_bytes=view.image_bytes+view.bss_bytes;grant.heap_bytes=view.heap_bytes;grant.stack_bytes=view.stack_bytes;
            grant.capabilities=127;grant.pages=1;
            apps[i].reset(new Ap01NativeAppPlatform(resident,backends[i].port(),grant));
            assert(!apps[i]->startMaintenance());assert(apps[i]->boot(reader,limits,view.digest)==R::Started);
        }
        assert(resident.registered()==2&&ap01Model.maintenanceStarts==1);
        assert(sharedApi[0]->ui.host==sharedApi[1]->ui.host&&sharedApi[0]->files.context!=sharedApi[1]->files.context);
        assert(sharedApi[0]->ui.app->count==1&&sharedApi[1]->ui.app->count==1);
        Ap01NativeAppShared::poll(&resident);
        assert(sharedTicks[0]==1&&sharedTicks[1]==1&&sharedPolls[0]==1&&sharedPolls[1]==1);
        ap01Model.activeChild=7;ap01Model.eventCode=0x11;ap01Model.eventKey=0x13;
        ap01Model.window->event(ap01Model.window->context,(void *)1);
        assert(ap01Model.activeChild==AP01_STOCK_SCREEN_COUNT&&ap01Model.stockEvents==0);
        Ap01NativeAppShared::poll(&resident);
        ap01Model.window->event(ap01Model.window->context,(void *)1);
        assert(ap01Model.activeChild==AP01_STOCK_SCREEN_COUNT+1&&ap01Model.stockEvents==0);
        ap01Model.eventKey=99;ap01Model.window->event(ap01Model.window->context,(void *)1);
        assert(ap01Model.stockEvents==1);
        // Verify AP01_CAP_POWER gating: ungranted app (127) gets UNSUPPORTED; bad size gets INVALID.
        Ap01PowerSnapshot ps{};
        assert(sharedApi[0]->power.snapshot(sharedApi[0]->power.context,&ps)==AP01_APP_INVALID);
        ps.struct_bytes=sizeof(ps);
        assert(sharedApi[0]->power.snapshot(sharedApi[0]->power.context,&ps)==AP01_APP_UNSUPPORTED);
        Ap01DeviceSettings ds{};ds.struct_bytes=sizeof(ds);
        assert(sharedApi[0]->power.settings(sharedApi[0]->power.context,&ds)==AP01_APP_UNSUPPORTED);
    }
    {
        // Verify granted AP01_CAP_POWER app reads power snapshot and device settings cleanly.
        ap01Model={};ap01Model.powerSnapshot.port_count=4;ap01Model.powerSnapshot.total_power_dw=650;
        ap01Model.powerSnapshot.ports[0].voltage_mv=20010;ap01Model.powerSnapshot.ports[0].current_ma=3250;
        ap01Model.deviceSettings.backlight=75;ap01Model.deviceSettings.buzzer_enabled=1;
        auto bytes=original;
        uint64_t caps=AP01_ALL_CAPS;
        memcpy(bytes.data()+32,&caps,sizeof(caps));
        memset(bytes.data()+192,0,32);uint8_t hash[32];syncSha256(bytes.data(),bytes.size(),hash);
        memcpy(bytes.data()+192,hash,32);
        AppPackageReader reader{&bytes,uint32_t(bytes.size()),read};
        AppPackageLimits limits{1u<<22,1u<<23,1u<<21,40960,AP01_ALL_CAPS,nullptr,3};AppPackageView view{};
        assert(appPackageValidate(reader,limits,view)==AppPackageError::Ok);
        Ap01ManifestEntry grant{};memcpy(grant.id,view.app_id,32);memcpy(grant.digest,view.digest,32);
        grant.image_bytes=view.image_bytes+view.bss_bytes;grant.heap_bytes=view.heap_bytes;grant.stack_bytes=view.stack_bytes;
        grant.capabilities=AP01_ALL_CAPS;grant.pages=1;grant.tasks=1;
        Backend backend;Ap01NativeAppPlatform platform(21,backend.port(),grant);
        assert(platform.bindWindow(&platform,ap01ModelStock)&&platform.startMaintenance());
        const auto &tbl=platform.table();
        Ap01PowerSnapshot ps{};ps.struct_bytes=sizeof(ps);
        assert(tbl.power.snapshot(tbl.power.context,&ps)==AP01_APP_OK);
        assert(ps.port_count==4&&ps.total_power_dw==650&&ps.ports[0].voltage_mv==20010&&ps.ports[0].current_ma==3250);
        Ap01DeviceSettings ds{};ds.struct_bytes=sizeof(ds);
        assert(tbl.power.settings(tbl.power.context,&ds)==AP01_APP_OK);
        assert(ds.backlight==75&&ds.buzzer_enabled==1&&ap01Model.powerCalls==1&&ap01Model.settingsCalls==1);
    }
    puts("native ABI 3 platform: shared two-App service/registry, single input/poll dispatch; real package/loader/provider/host; 16 boot, maintenance-first, per-App grants, quota, immutable C binding, power capability gating and failure-retention scenarios passed (host App entry substitutes)");
}
