// Run the production service owner, maintenance and Wi-Fi state machines.
// ROM/VFS/thread endpoints are substitutes; no executor or device is started.
#include "native_services.h"
#include "native_io.h"
#include "native_vfs.h"
#include "native_wifi_switch.h"
#include "native_slot.h"
#include "app_files.h"
#include "app_network.h"
#include "app_binding.h"
#include "native_maintenance.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <string>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
namespace {
bool stockBusy=false;
unsigned threads=0,slotReads=0;
struct StopMaintenanceModel {};
struct AppWire {
    Ap01NetworkOps api{};
    int listener=0,udp=0,client=0;
    bool busy=false;
    unsigned responses=0,closed=0;
    static int listen(void *,uint16_t port,bool udp){return udp?port==8767?2:-1:port==18081?1:-1;}
    static int accept(void *p,int fd){
        auto &w=*(AppWire *)p;assert(fd==1&&!w.busy);w.busy=true;return 3;
    }
    static int poll(void *,int,unsigned events){return int(events);}
    static int close(void *p,int fd){
        auto &w=*(AppWire *)p;assert(fd==3&&w.busy);w.busy=false;++w.closed;return 0;
    }
    static int receive(void *p,int fd,uint8_t *,uint32_t,Ap01Peer *peer){
        auto &w=*(AppWire *)p;assert(fd==2&&w.busy&&peer);
        assert(w.api.close(w.api.context,w.client)==0&&w.busy);
        peer->port=1234;return 0;
    }
    static int send(void *p,int fd,const uint8_t *payload,uint32_t bytes,const Ap01Peer *peer){
        auto &w=*(AppWire *)p;assert(fd==3&&w.busy&&!peer&&bytes==2&&!memcmp("OK",payload,2));
        ++w.responses;return int(bytes);
    }
    void request(){
        client=api.accept(api.context,listener);assert(client>0);
        assert(api.send(api.context,client,(const uint8_t *)"OK",2,102)==2);
        uint8_t byte=0;Ap01Peer peer{};
        assert(api.receive_from(api.context,udp,&byte,1,&peer)==0&&!busy);
    }
};
struct MaintenanceWire {
    void *(*run)(void *)=nullptr;
    void *state=nullptr;
    AppWire *app=nullptr;
    unsigned polls=0,accepted=0,closed=0;
    const char *request=nullptr;
    size_t read=0;
    std::string reply;
} wire;
}
extern "C" const uint8_t ap01_native_manifest[256]={};
extern "C" void *ap01_window_services(){return nullptr;}
namespace ap01_native {
uint64_t nowMs(){return 100;}
bool firmwareBusy(){return stockBusy;}
bool wifiMac(char (&out)[13]){memcpy(out,"AABBCCDDEEFF",13);return true;}
int thread(uint32_t *id,const char *name,void *(*entry)(void *),unsigned stack,void *state){
    assert(entry);
    if(!strcmp(name,"ap01-maint")){assert(stack==16384);wire.run=entry;wire.state=state;}
    else if(!strcmp(name,"ap01-bootlog"))assert(stack==6144&&slotReads==1);
    else assert(!strcmp(name,"ap01-netlog")&&stack==4096);
    *id=++threads;return 0;
}
int listenerObserved(unsigned port,bool udp,void *,Ap01NetEventSink){assert(port==18080&&!udp);return 10;}
int waitFdResult(int fd,unsigned events,uint64_t deadline){
    assert(fd==10&&events==1&&deadline==1100&&wire.app);
    if(wire.polls==64)throw StopMaintenanceModel{};
    wire.app->request();
    if(wire.polls++==0)return -EIO; // readiness failure before first accept
    return 1;
}
int accept(int fd){
    assert(fd==10);
    if(wire.polls==2)return -1;
    ++wire.accepted;wire.read=0;wire.reply.clear();return 11;
}
int receiveResult(void *p,uint8_t *out,size_t len,uint64_t deadline){
    assert(*(int *)p==11&&deadline==5100);
    size_t remaining=strlen(wire.request+wire.read);
    if(remaining>len)remaining=len;
    memcpy(out,wire.request+wire.read,remaining);wire.read+=remaining;
    return int(remaining);
}
int sendResult(void *p,const uint8_t *in,size_t len,uint64_t deadline){
    assert(*(int *)p==11&&deadline==5100);
    wire.reply.append((const char *)in,len);return int(len);
}
int closeFdResult(int fd){
    assert(fd==11);
    assert(wire.reply.find("HTTP/1.1 200 ")==0&&wire.reply.find("ap01-maintenance")!=std::string::npos);
    return ++wire.closed==1?-EIO:0;
}
int transportError(int){return -ECONNABORTED;}
int wifiLinkState(){return 100;}
const char *updateSlot(){assert(false);return nullptr;}
int flashOpen(Flash *,uint32_t){assert(false);return -1;}
int flashWrite(Flash *,uint32_t,const void *,uint32_t){assert(false);return -1;}
int flashVerify(Flash *,uint32_t){assert(false);return -1;}
void flashClose(Flash *){assert(false);}
void pause(unsigned){assert(false);}
void reboot(){assert(false);}
}
Ap01VfsOps ap01RomVfs(){
    Ap01VfsOps p{};
    p.prepare=[](void *,const char *){return 0;};
    p.exists=[](void *,const char *){return 0;};
    p.open=[](void *,const char *,unsigned mode){assert(!mode);return -1;};
    return p;
}
int ap01SelectedSlot(){++slotReads;return 0;}
bool ap01InspectSlot(unsigned,Ap01SlotImage &){assert(false);return false;}
int ap01SelectSlot(unsigned){assert(false);return -1;}
int ap01DeviceCodeLoad(const Ap01VfsOps &,char out[9]){memcpy(out,"01234567",9);return 0;}
int ap01DiagnosticFile(void *,const char *,uint32_t,uint8_t *,unsigned,uint32_t *){assert(false);return -1;}
int ap01DiagnosticFlash(void *,uint32_t,uint8_t *,unsigned){assert(false);return -1;}
Ap01WifiProfilesPort ap01WifiProfilesNativePort(void *context,bool (*busy)(void *)){
    Ap01WifiProfilesPort p{};p.context=context;p.busy=busy;return p;
}
Ap01WifiSwitchPort ap01WifiSwitchNativePort(void *context,bool (*busy)(void *)){
    Ap01WifiSwitchPort p{};p.context=context;p.profiles=ap01WifiProfilesNativePort(context,busy);
    p.recover=[](void *,Ap01WifiProfile &){return -ENOENT;};
    p.apply=[](void *,const Ap01WifiProfile &,bool){assert(false);return -1;};
    p.online=[](void *,const char *){assert(false);return false;};
    p.journal=[](void *,const Ap01WifiProfile *){assert(false);return -1;};
    return p;
}
int main(){
    Ap01NativeServices services;
    assert(!services.tryAppOperation());
    assert(services.start({},1,nullptr,nullptr)&&threads==3&&slotReads==1);
    assert(!services.busy());
    AppWire app;
    Ap01AppNetwork adapter({&app,AppWire::listen,AppWire::accept,AppWire::close,
                           AppWire::poll,AppWire::receive,AppWire::send},
                           nullptr,[](void *,uint64_t *time){*time=100;return true;},
                           [](void *){return false;},18081,8767);
    app.api=adapter.table();app.listener=app.api.listen(app.api.context,18081,0);
    app.udp=app.api.listen(app.api.context,8767,1);assert(app.listener>0&&app.udp>0);
    wire.app=&app;wire.request="GET /health HTTP/1.1\r\nAuthorization: Bearer 01234567\r\n\r\n";
    try {wire.run(wire.state);assert(false);}
    catch(const StopMaintenanceModel &) {}
    assert(services.listening()&&wire.accepted==62&&wire.closed==62&&app.responses==64&&app.closed==64);
    Ap01AppWriteGate gate(&services,[](void *p){return ((Ap01NativeServices *)p)->tryAppOperation();},
        [](void *p){((Ap01NativeServices *)p)->endAppOperation();});
    assert(gate.writes(true));
    struct Write {std::mutex mutex;std::condition_variable condition;bool entered=false,release=false;unsigned calls=0;} write;
    Ap01VfsOps disk{};disk.context=&write;
    disk.open=[](void *,const char *,unsigned){return 7;};disk.close=[](void *,int){return 0;};
    disk.mkdir=[](void *,const char *){return 0;};
    disk.write=[](void *p,int,const void *,size_t){auto &w=*(Write *)p;
        std::unique_lock<std::mutex> lock(w.mutex);++w.calls;w.entered=true;w.condition.notify_all();
        assert(w.condition.wait_for(lock,std::chrono::seconds(5),[&]{return w.release;}));return -1;};
    Ap01AppFiles files(disk,"/app");files.bindGate(gate);auto vfs=files.table();
    int fd=vfs.open(vfs.context,"/app/value",1);assert(fd>0);
    std::thread writer([&]{assert(vfs.write(vfs.context,fd,"x",1)==-1);});
    {std::unique_lock<std::mutex> lock(write.mutex);
        assert(write.condition.wait_for(lock,std::chrono::seconds(5),[&]{return write.entered;}));}
    assert(!services.tryAppOperation()&&services.selectWifi("test")==-EBUSY);
    assert(gate.writable()); // Short operation contention never revokes health approval.
    {std::lock_guard<std::mutex> lock(write.mutex);write.release=true;write.condition.notify_all();}writer.join();
    assert(write.calls==1&&gate.writable());
    Ap01AppBindingBridge binding;
    Ap01AppBinding callbacks{};callbacks.context=&vfs;
    callbacks.principal=[](void *,const char *,char *)->int32_t{return 401;};
    callbacks.online=[](void *)->int32_t{return 1;};
    callbacks.pairing=[](void *p,const Ap01AppHttpRequest *,uint64_t,
            Ap01Reply emit,void *reply)->int32_t{
        auto &io=*(Ap01VfsOps *)p;unsigned status=io.mkdir(io.context,"/app/paired")?503:200;
        return emit(reply,status,(const uint8_t *)"{}",2);
    };
    assert(binding.bind(callbacks)==AP01_APP_OK);
    LittleFSClass fs(ap01RomVfs(),"/maintenance");Ap01MaintenancePort port{};port.context=&services;
    port.enterOperation=[](void *p){return ((Ap01NativeServices *)p)->tryAppOperation();};
    port.leaveOperation=[](void *p){((Ap01NativeServices *)p)->endAppOperation();};
    auto bridge=binding.bridge();assert(bridge.coordinatesWrites);
    Ap01Maintenance maintenance(fs,port,bridge,"AABBCCDDEEFF",1);assert(maintenance.begin());
    Ap01HttpRequest pair{};pair.method="POST";pair.path="/api/pairing";
    assert(maintenance.handle(pair,100).status==200);maintenance.afterResponse(true);
    assert(services.tryAppOperation());services.endAppOperation();
    stockBusy=true;
    assert(maintenance.handle(pair,100).status==503);maintenance.afterResponse(false);
    stockBusy=false;
    // Older adapters still hold the outer lock; a nested coordinated writer
    // would fail, proving why the ABI 3 adapter explicitly delegates ownership.
    bridge.coordinatesWrites=false;
    Ap01Maintenance legacy(fs,port,bridge,"AABBCCDDEEFF",1);assert(legacy.begin());
    assert(legacy.handle(pair,100).status==503);legacy.afterResponse(true);
    assert(services.tryAppOperation());
    assert(!gate.enter()&&vfs.open(vfs.context,"/app/other",1)<0);
    assert(!services.tryAppOperation());
    assert(services.selectWifi("test")==-EBUSY);
    services.endAppOperation();
    stockBusy=true;
    assert(services.busy()); // Must agree with the App operation gate.
    assert(!services.tryAppOperation());
    assert(!gate.enter()&&vfs.write(vfs.context,fd,nullptr,0)<0&&write.calls==1);
    assert(services.selectWifi("test")==-EBUSY);
    stockBusy=false;
    assert(!services.busy());
    assert(services.tryAppOperation()); // Rejection must release the lock.
    services.endAppOperation();
    assert(gate.enter());gate.leave();
    assert(services.selectWifi("test")==0);
    assert(services.busy()&&!services.tryAppOperation());
    assert(!gate.enter()&&vfs.open(vfs.context,"/app/other",1)<0);
    assert(vfs.close(vfs.context,fd)==0);
    puts("native services: original OTA busy propagation, operation lock release and queued Wi-Fi exclusion and both listeners responding through transport failures passed (ROM/VFS/thread substitutes)");
}
