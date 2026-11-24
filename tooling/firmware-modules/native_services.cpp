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
extern "C" const uint8_t ap01_native_manifest[256];
using namespace ap01_native;
struct Ap01NativeServices::State {
    static const uint32_t budget[6];
    Ap01HttpWorkspace httpWorkspace;
    Flash updateFlash;
    char firmwareBuild[33]={};
    int bootSlot=-1;
    // Historical on-device namespace: keep existing OTA/slot journals readable.
    // VFS prepare creates it when absent; no App installation is required.
    LittleFSClass fs{ap01RomVfs(),"/resource/codex-status"};
    std::unique_ptr<Ap01Maintenance> maintenance;
    Ap01WifiTrace trace;
    static Ap01WifiSwitchPort switchPort(State *s) {
        auto p=ap01WifiSwitchNativePort(s,wifiBlocked);
        p.trace=[](void *p,int stage,int result,int state){
            ((State *)p)->trace.add(uint32_t(nowMs()),Ap01WifiTrace::WifiStage,stage,result,state,0);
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
    static void firmwareReboot(void *) {reboot();}
    static int runningSlot(void *p) {return ((State *)p)->bootSlot;}
    static bool inspectSlot(void *,unsigned slot,Ap01SlotImage &out) {return ap01InspectSlot(slot,out);}
    static int selectSlot(void *,unsigned slot) {return ap01SelectSlot(slot);}
    static bool bootHealthy(void *p) {
        auto &s=*(State *)p;
        return s.listening.load(std::memory_order_acquire)&&s.healthy&&s.healthy(s.healthContext);
    }

    static void *run(void *p) {
        auto &s=*(State *)p;
        int fd=listener(18080);if(fd<0)return nullptr;
        s.heartbeat.store(uint32_t(nowMs()),std::memory_order_release);
        s.listening.store(true,std::memory_order_release);
        while(!s.stop.load(std::memory_order_acquire)) {
            s.heartbeat.store(uint32_t(nowMs()),std::memory_order_release);
            s.maintenance->tick(nowMs());
            if(enterOperation(&s)){s.wifi.tick(nowMs());leaveOperation(&s);}
            if(!waitFd(fd,1,nowMs()+1000))continue;
            int client=ap01_native::accept(fd);if(client<0)continue;
            Ap01Stream io{&client,receive,send};uint64_t now=nowMs();
            bool sent=ap01ServeMaintenanceHttp(*s.maintenance,io,now,now+5000,&s.httpWorkspace);
            closeFd(client);s.maintenance->afterResponse(sent);
        }
        s.listening.store(false,std::memory_order_release);closeFd(fd);return nullptr;
    }
};
#if defined(__riscv)
__attribute__((section(".ap01_platform_budget"),used))
#endif
const uint32_t Ap01NativeServices::State::budget[6]={sizeof(State),sizeof(Ap01Maintenance),sizeof(Ap01NativeServices),sizeof(Ap01WifiSwitch),sizeof(LittleFSClass),sizeof(Ap01HttpWorkspace)};
Ap01NativeServices::Ap01NativeServices()=default;
Ap01NativeServices::~Ap01NativeServices()=default;
bool Ap01NativeServices::start(const Ap01MaintenanceBridge &bridge,uint64_t boot,void *context,bool (*healthy)(void *)) {
    if(state)return false;
    auto s=std::unique_ptr<State>(new(std::nothrow) State);if(!s)return false;
    char mac[13];if(!wifiMac(mac)||!s->fs.begin(false,"/resource",10,"resource"))return false;
    s->appBinding=bridge;s->healthContext=context;s->healthy=healthy;s->bootSlot=ap01SelectedSlot();
    s->updateContext=updateContext;s->updateHandler=updateHandler;
    s->statusContext=statusContext;s->statusSnapshot=statusSnapshot;
    s->runtimeContext=runtimeContext;s->runtimeSnapshot=runtimeSnapshot;
    const char *hex="0123456789abcdef";
    for(unsigned i=0;i<16;++i){uint8_t v=ap01_native_manifest[36+i];s->firmwareBuild[2*i]=hex[v>>4];s->firmwareBuild[2*i+1]=hex[v&15];}
    Ap01MaintenancePort port{s.get(),
        {s.get(),State::firmwareBusy,State::firmwareOpen,State::firmwareWrite,State::firmwareVerify,State::firmwareCommit,State::firmwareClose,s->firmwareBuild,State::firmwareReboot,State::runningSlot,State::inspectSlot,State::selectSlot,State::bootHealthy},
        ap01WifiProfilesNativePort(s.get(),State::diagnosticBusy),
        {s.get(),ap01DiagnosticFile,ap01DiagnosticFlash,State::diagnosticBusy,
         [](void *p,Ap01WifiTraceSnapshot &out){return ((State *)p)->trace.read(out);}},
        [](void *,char out[9]){return ap01DeviceCodeLoad(ap01RomVfs(),out);}};
    port.diagnostic.romBuild=s->firmwareBuild;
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
    live.store(state.get(),std::memory_order_release);return true;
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
