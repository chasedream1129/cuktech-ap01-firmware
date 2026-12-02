#include "native_services.h"
#include "native_maintenance.h"
#include "native_wifi_switch.h"
#include "native_wifi_profiles_port.h"
#include "native_device_code.h"
#include "native_slot.h"
#include "native_io.h"
#include "native_vfs.h"
#include "screen_port.h"
#include <new>
#include <time.h>
#include "network_log.h"
extern "C" const uint8_t ap01_native_manifest[256];
using namespace ap01_native;
struct Ap01NativeServices::State {
    static const uint32_t budget[6];
    Ap01HttpWorkspace httpWorkspace;
    Ap01NativeServices *owner=nullptr;
    Flash updateFlash;
    char firmwareBuild[33]={};
    int bootSlot=-1;
    // Historical on-device namespace: keep existing OTA/slot journals readable.
    // VFS prepare creates it when absent; no App installation is required.
    LittleFSClass fs{ap01RomVfs(),"/resource/codex-status"};
    std::unique_ptr<Ap01Maintenance> maintenance;
    Ap01WifiTrace trace;
    uint64_t bootId=0;
    Ap01NetworkLog networkLog;
    std::atomic<bool> logStarted{false};
    void networkEvent(unsigned service,Ap01NetEvent event,int value) {
        networkLog.note(service,event,value,uint32_t(nowMs()));
    }
    static void *runLog(void *p) {
        auto &s=*static_cast<State *>(p);
        LittleFSClass files(ap01RomVfs(),"/resource/ap01-diag");
        while (!s.stop.load(std::memory_order_acquire)) {
            uint64_t now=nowMs();
            time_t utc=time(nullptr);
            s.networkLog.tick(files,s.bootId,s.bootSlot,s.firmwareBuild,now,
                              utc>=1600000000 ? uint32_t(utc) : 0);
            pause(10000);
        }
        return nullptr;
    }
    static Ap01WifiSwitchPort switchPort(State *s) {
        auto p=ap01WifiSwitchNativePort(s,wifiBlocked);
        p.trace=[](void *p,int stage,int result,int state){
            ((State *)p)->trace.add(uint32_t(nowMs()),Ap01WifiTrace::WifiStage,stage,result,state,0);
            ((State *)p)->networkEvent(2,Ap01NetEvent::Wifi,state);
        };return p;
    }
    Ap01WifiSwitch wifi{switchPort(this)};
    std::atomic<bool> listening{false},stop{false},ready{false};
    std::atomic<uint32_t> heartbeat{0};
    std::atomic_flag operation=ATOMIC_FLAG_INIT;
    static bool enterOperation(void *p){return !((State *)p)->operation.test_and_set(std::memory_order_acquire);}
    static void leaveOperation(void *p){((State *)p)->operation.clear(std::memory_order_release);}
    void *updateContext=nullptr;
    Ap01HttpReply (*updateHandler)(void *,const Ap01HttpRequest &,const char *,uint64_t)=nullptr;
    void *statusContext=nullptr;
    void (*statusSnapshot)(void *,Ap01SupervisorSnapshot &)=nullptr;
    void *runtimeContext=nullptr;
    Ap01RuntimeSnapshot (*runtimeSnapshot)(void *)=nullptr;
    void *healthContext=nullptr;
    bool (*healthy)(void *)=nullptr;
    Ap01MaintenanceBridge appBinding;
    static bool wifiBlocked(void *p) {auto &s=*(State *)p;return ap01_native::firmwareBusy()||(s.maintenance&&s.maintenance->active());}
    static bool firmwareBusy(void *p) {return ap01_native::firmwareBusy()||((State *)p)->wifi.busy();}
    static bool diagnosticBusy(void *p) {return firmwareBusy(p)||wifiBlocked(p);}
    static void firmwareClose(void *p) {
        Flash &f=((State *)p)->updateFlash;
        if(f.fd>=0){flashClose(&f);f.fd=-1;}
    }
    static bool firmwareOpen(void *p,uint32_t length) {
        Flash &f=((State *)p)->updateFlash;if(f.fd>=0)return false;
        const char *slot=updateSlot();
        if(!slot||(strcmp(slot,"/dev/fw1")&&strcmp(slot,"/dev/fw2")))return false;
        State &r=*(State *)p;
        if(r.bootSlot<0||ap01SelectedSlot()!=r.bootSlot||strcmp(slot,r.bootSlot?"/dev/fw1":"/dev/fw2"))return false;
        f.flip=0;
        int result=flashOpen(&f,length);
        if(result||f.fd<=0){firmwareClose(p);return false;}return true;
    }
    static bool firmwareWrite(void *p,uint32_t offset,const uint8_t *bytes,size_t length) {
        Flash &f=((State *)p)->updateFlash;if(f.fd<0||!length||length>32768)return false;
        uint8_t scratch[1024];
        while(length){unsigned n=length>sizeof(scratch)?sizeof(scratch):length;memcpy(scratch,bytes,n);
            if(flashWrite(&f,offset,scratch,n))return false;
            offset+=n;bytes+=n;length-=n;
        }return true;
    }
    static bool firmwareVerify(void *p,uint32_t length) {
        Flash &f=((State *)p)->updateFlash;
        return f.fd>=0&&!flashVerify(&f,length);
    }
    static int firmwareCommit(void *p) {int slot=((State *)p)->bootSlot;return slot<0?-1:ap01SelectSlot(unsigned(slot)^1);}
    static void firmwareReboot(void *) {pause(750);reboot();}
    static int runningSlot(void *p) {return ((State *)p)->bootSlot;}
    static bool inspectSlot(void *,unsigned slot,Ap01SlotImage &out) {return ap01InspectSlot(slot,out);}
    static int selectSlot(void *,unsigned slot) {return ap01SelectSlot(slot);}
    static bool bootHealthy(void *p) {
        auto &s=*(State *)p;
        return s.listening.load(std::memory_order_acquire)&&s.healthy&&s.healthy(s.healthContext);
    }

    void maintenanceEvent(Ap01NetEvent event,int value){networkEvent(1,event,value);}
    struct Client {State *state;int fd;};
    static int maintenanceReceive(void *p,uint8_t *out,size_t n,uint64_t deadline){
        auto &client=*(Client *)p;
        int result=receiveResult(&client.fd,out,n,deadline);
        if(result<0)client.state->maintenanceEvent(Ap01NetEvent::Receive,result);
        return result;
    }
    static int maintenanceSend(void *p,const uint8_t *in,size_t n,uint64_t deadline){
        auto &client=*(Client *)p;
        int result=sendResult(&client.fd,in,n,deadline);
        if(result<0)client.state->maintenanceEvent(Ap01NetEvent::Send,result);
        return result;
    }
    static void *run(void *p) {
        auto &s=*(State *)p;
        int fd=listenerObserved(18080,false,&s,[](void *p,Ap01NetEvent event,int value){
            ((State *)p)->maintenanceEvent(event,value);
        });
        if(fd<0)return nullptr;
        s.maintenanceEvent(Ap01NetEvent::Listen,0);
        s.maintenanceEvent(Ap01NetEvent::Occupancy,1);
        s.heartbeat.store(uint32_t(nowMs()),std::memory_order_release);
        s.listening.store(true,std::memory_order_release);
        uint64_t nextLinkSample=0;
        while(!s.stop.load(std::memory_order_acquire)) {
            uint64_t sampled=nowMs();
            s.heartbeat.store(uint32_t(sampled),std::memory_order_release);
            if (sampled>=nextLinkSample) {
                nextLinkSample=sampled+10000;
                s.networkEvent(2,Ap01NetEvent::Wifi,wifiLinkState());
            }
            s.maintenance->tick(nowMs());
            if(enterOperation(&s)){s.wifi.tick(nowMs());leaveOperation(&s);}
            int ready=waitFdResult(fd,1,nowMs()+1000);
            if(ready<0)s.maintenanceEvent(Ap01NetEvent::Poll,ready);
            if(ready<=0)continue;
            int client=ap01_native::accept(fd);
            if(client<0){
                int error=transportError();
                if(error!=-4&&error!=-11)s.maintenanceEvent(Ap01NetEvent::Accept,error);
                continue;
            }
            s.maintenanceEvent(Ap01NetEvent::Accept,0);
            s.maintenanceEvent(Ap01NetEvent::Occupancy,2);
            Client connection{&s,client};
            Ap01Stream io{&connection,maintenanceReceive,maintenanceSend};uint64_t now=nowMs();
            bool sent=ap01ServeMaintenanceHttp(*s.maintenance,io,now,now+5000,&s.httpWorkspace);
            s.maintenanceEvent(Ap01NetEvent::Close,closeFdResult(client));
            s.maintenanceEvent(Ap01NetEvent::Occupancy,1);
            s.maintenance->afterResponse(sent);
        }
        s.listening.store(false,std::memory_order_release);
        s.maintenanceEvent(Ap01NetEvent::Close,closeFdResult(fd));
        s.maintenanceEvent(Ap01NetEvent::Occupancy,0);
        s.maintenanceEvent(Ap01NetEvent::Listen,1);return nullptr;
    }
};
#if defined(__riscv)
__attribute__((section(".ap01_platform_budget"),used))
#endif
const uint32_t Ap01NativeServices::State::budget[6]={sizeof(State),sizeof(Ap01Maintenance),sizeof(Ap01NativeServices),sizeof(Ap01WifiSwitch),sizeof(LittleFSClass),sizeof(Ap01HttpWorkspace)};
Ap01NativeServices::Ap01NativeServices()=default;
Ap01NativeServices::~Ap01NativeServices()=default;
void *Ap01NativeServices::runBootTrace(void *p) {
    auto &owner=*static_cast<Ap01NativeServices *>(p);
    LittleFSClass files(ap01RomVfs(),"/resource/ap01-diag");
    char build[33]={};
    const char *hex="0123456789abcdef";
    for(unsigned i=0;i<16;++i){uint8_t v=ap01_native_manifest[36+i];build[2*i]=hex[v>>4];build[2*i+1]=hex[v&15];}
    uint32_t beat=0;
    for(unsigned sample=0;sample<480;++sample) {
        uint32_t now=uint32_t(nowMs());
        if(auto *state=owner.live.load(std::memory_order_acquire)) {
            owner.bootLog.note(Ap01BootEvent::Health,State::bootHealthy(state)?1:0,now);
            if(sample<40||sample%40==0)beat=state->heartbeat.load(std::memory_order_acquire);
        }
        // Fast initial observations, then at most one VFS attempt every 2s.
        if(sample<40||sample%8==0)owner.bootLog.save(files,owner.traceBoot,owner.traceSlot,build,now,beat);
        pause(250);
    }
    owner.bootLog.stop();
    owner.bootLog.save(files,owner.traceBoot,owner.traceSlot,build,uint32_t(nowMs()),owner.heartbeat());
    return nullptr;
}
bool Ap01NativeServices::startBootDiagnostics(uint64_t boot) {
    unsigned idle=BootIdle;
    if(!boot||!bootWorker.compare_exchange_strong(idle,BootStarting))return false;
    traceBoot=boot;traceSlot=ap01SelectedSlot();
    // Evidence exists even if maintenance cannot mount, allocate, or listen.
    bootLog.note(Ap01BootEvent::Health,-1,uint32_t(nowMs()));
    uint32_t worker=0;
    bool started=!thread(&worker,"ap01-bootlog",runBootTrace,6144,this);
    bootWorker.store(started?BootStarted:BootIdle,std::memory_order_release);
    return started;
}
void Ap01NativeServices::bootEvent(Ap01BootEvent kind,int32_t value) {
    if(bootTracing())bootLog.note(kind,value,uint32_t(nowMs()));
}
#if defined(__riscv)
bool ap01BootTracing(void *services) {
    return services&&static_cast<Ap01NativeServices *>(services)->bootTracing();
}
void ap01BootEvent(Ap01BootEvent kind,int32_t value) {
    auto *owner=static_cast<Ap01NativeServices *>(ap01_window_services());
    if(owner)owner->bootEvent(kind,value);
}
#endif
bool Ap01NativeServices::start(const Ap01MaintenanceBridge &bridge,uint64_t boot,void *context,bool (*healthy)(void *)) {
    if(state)return false;
    if(bootWorker.load(std::memory_order_acquire)==BootIdle)startBootDiagnostics(boot);
    auto s=std::unique_ptr<State>(new(std::nothrow) State);if(!s)return false;
    char mac[13];if(!wifiMac(mac)||!s->fs.begin(false,"/resource",10,"resource"))return false;
    s->owner=this;s->bootId=boot;s->appBinding=bridge;s->healthContext=context;s->healthy=healthy;
    s->bootSlot=bootWorker.load(std::memory_order_acquire)==BootStarted?traceSlot:ap01SelectedSlot();
    s->updateContext=updateContext;s->updateHandler=updateHandler;
    s->statusContext=statusContext;s->statusSnapshot=statusSnapshot;
    s->runtimeContext=runtimeContext;s->runtimeSnapshot=runtimeSnapshot;
    const char *hex="0123456789abcdef";
    for(unsigned i=0;i<16;++i){uint8_t v=ap01_native_manifest[36+i];s->firmwareBuild[2*i]=hex[v>>4];s->firmwareBuild[2*i+1]=hex[v&15];}
    Ap01MaintenancePort port{s.get(),
        {s.get(),State::firmwareBusy,State::firmwareOpen,State::firmwareWrite,State::firmwareVerify,State::firmwareCommit,State::firmwareClose,s->firmwareBuild,State::firmwareReboot,State::runningSlot,State::inspectSlot,State::selectSlot,State::bootHealthy,&progress},
        ap01WifiProfilesNativePort(s.get(),State::diagnosticBusy),
        {s.get(),ap01DiagnosticFile,ap01DiagnosticFlash,State::diagnosticBusy,
         [](void *p,Ap01WifiTraceSnapshot &out){return ((State *)p)->trace.read(out);}},
        [](void *,char out[9]){return ap01DeviceCodeLoad(ap01RomVfs(),out);}};
    port.firmware.trialTrace=[](void *p,int safety){
        static_cast<State *>(p)->owner->bootEvent(Ap01BootEvent::Trial,safety);
    };
    port.diagnostic.romBuild=s->firmwareBuild;
    port.diagnostic.logStatus=[](void *p,uint32_t &seq,uint32_t &errors,uint32_t &dropped){
        auto &s=*static_cast<State *>(p);
        s.networkLog.status(seq,errors,dropped);return s.logStarted.load();
    };
    if(runtimeSnapshot)port.diagnostic.runtime=[](void *p){
        auto &s=*(State *)p;return s.runtimeSnapshot(s.runtimeContext);
    };
    if(statusSnapshot)port.appStatus=[](void *p,Ap01SupervisorSnapshot &out){
        auto &s=*(State *)p;s.statusSnapshot(s.statusContext,out);
    };
    if(updateHandler)port.appUpdate=[](void *p,const Ap01HttpRequest &request,const char *principal,uint64_t now){
        auto &s=*(State *)p;return s.updateHandler(s.updateContext,request,principal,now);
    };
    port.enterOperation=State::enterOperation;port.leaveOperation=State::leaveOperation;
    s->maintenance.reset(new(std::nothrow) Ap01Maintenance(s->fs,port,bridge,mac,boot));
    if(!s->maintenance||!s->maintenance->begin(nowMs()))return false;
    s->wifi.begin(nowMs());s->ready.store(true,std::memory_order_release);
    uint32_t worker=0;
    // Publish before the executor starts; UI only reads the published State.
    state=std::move(s);
    if(thread(&worker,"ap01-maint",State::run,16384,state.get())) {state.reset();return false;}
    state->logStarted.store(!thread(&worker,"ap01-netlog",State::runLog,4096,state.get()));
    live.store(state.get(),std::memory_order_release);return true;
}
void Ap01NativeServices::networkEvent(unsigned service,Ap01NetEvent event,int value){
    if(auto *s=live.load(std::memory_order_acquire))s->networkEvent(service,event,value);
}
bool Ap01NativeServices::tryAppOperation(){
    auto *s=live.load(std::memory_order_acquire);
    if(!s||!s->ready.load(std::memory_order_acquire)||!State::enterOperation(s))return false;
    if(State::firmwareBusy(s)||s->maintenance->active()){State::leaveOperation(s);return false;}
    return true;
}
void Ap01NativeServices::endAppOperation(){auto *s=live.load(std::memory_order_acquire);if(s)State::leaveOperation(s);}
bool Ap01NativeServices::busy() const {auto *s=live.load(std::memory_order_acquire);return s&&(!s->ready.load(std::memory_order_acquire)||s->maintenance->active()||State::firmwareBusy(s));}
bool Ap01NativeServices::listening() const {auto *s=live.load(std::memory_order_acquire);return s&&s->listening.load(std::memory_order_acquire);}
uint32_t Ap01NativeServices::heartbeat() const {auto *s=live.load(std::memory_order_acquire);return s?s->heartbeat.load(std::memory_order_acquire):0;}
int Ap01NativeServices::selectWifi(const char *ssid) {
    auto *s=live.load(std::memory_order_acquire);if(!s||!s->ready.load(std::memory_order_acquire)||State::wifiBlocked(s))return -16;
    if(!State::enterOperation(s))return -16;
    int result=State::wifiBlocked(s)?-16:s->wifi.request(ssid,uint32_t(nowMs()));
    State::leaveOperation(s);return result;
}
int Ap01NativeServices::wifiState() const {auto *s=live.load(std::memory_order_acquire);return s?int(s->wifi.feedback(uint32_t(nowMs()))):int(Ap01WifiSwitch::Unavailable);}
extern "C" int ap01WifiSelect(const char *ssid) {
    auto *services=(Ap01NativeServices *)ap01_window_services();return services?services->selectWifi(ssid):-16;
}
extern "C" int ap01WifiSelectionState() {
    auto *services=(Ap01NativeServices *)ap01_window_services();return services?services->wifiState():int(Ap01WifiSwitch::Unavailable);
}

void Ap01NativeServices::traceMenu(int event,int a,int b,int c,int d) {
    auto *s=live.load(std::memory_order_acquire);if(s)s->trace.add(uint32_t(nowMs()),event,a,b,c,d);
}
extern "C" void ap01WifiMenuTrace(int event,int a,int b,int c,int d) {
    auto *services=(Ap01NativeServices *)ap01_window_services();
    if(services)services->traceMenu(event,a,b,c,d);
}
