#pragma once
#include "app_boot.h"
#include "app_manifest.h"
#include "app_binding.h"
#include "app_files.h"
#include "app_network.h"
#include "native_services.h"

class Ap01NativeAppPlatform;
// One resident service/window/registry owner, shared by all App contexts.
class Ap01NativeAppShared {
    friend class Ap01NativeAppPlatform;
    Ap01AppBindingBridge binding;
    Ap01NativeServices services;
    Ap01AppWriteGate writeGate;
    ap01_screen_host host{};
    ap01_window window{};
    ap01_screen_app apps[AP01_MANIFEST_APPS]{};
    Ap01NativeAppPlatform *contexts[AP01_MANIFEST_APPS]{};
    Ap01NativeAppPlatform *dispatch=nullptr;
    const uint64_t bootId;
    const uint32_t capacity;
    uint32_t count=0;
    bool maintenanceStarted=false;
    void *pollContext=nullptr;
    void (*pollHook)(void *,bool)=nullptr;
    std::atomic<uint32_t> heartbeat{0};
    std::atomic<bool> windowPresent{false};
    static bool healthy(void *);
    static void event(void *,void *);
    static void blocked(ap01_screen_host *,int);
public:
    explicit Ap01NativeAppShared(uint64_t boot,uint32_t appCapacity):
        writeGate(&services,[](void *p){return ((Ap01NativeServices *)p)->tryAppOperation();},
            [](void *p){((Ap01NativeServices *)p)->endAppOperation();}),bootId(boot),capacity(appCapacity){}
    Ap01NativeAppShared(const Ap01NativeAppShared &)=delete;
    Ap01NativeAppShared &operator=(const Ap01NativeAppShared &)=delete;
    bool bindWindow(void *,void (*)(void *));
    bool startMaintenance();
    bool listening()const{return services.listening();}
    bool tryAppOperation(){return services.tryAppOperation();}
    void endAppOperation(){services.endAppOperation();}
    uint64_t bootIdentity()const{return bootId;}
    void startBootDiagnostics(){services.startBootDiagnostics(bootId);}
    uint32_t maintenanceBeat()const{return services.heartbeat();}
    bool attachedWindow()const{return windowPresent.load(std::memory_order_acquire);}
    Ap01AppWriteGate &transactionGate(){return writeGate;}
    Ap01UpdateProgress &updateProgress(){return services.progress;}
    bool writes(bool allow){return writeGate.writes(allow);}
    bool writesDrained()const{return writeGate.drained();}
    void appUpdate(void *context,Ap01HttpReply (*handler)(void *,const Ap01HttpRequest &,const char *,uint64_t)){services.appUpdate(context,handler);}
    void appStatus(void *context,void (*snapshot)(void *,Ap01SupervisorSnapshot &)){services.appStatus(context,snapshot);}
    void appRuntime(void *context,Ap01RuntimeSnapshot (*snapshot)(void *)){services.appRuntime(context,snapshot);}
    // Set by the resident owner before binding the window; never by an App.
    void onPoll(void *context,void (*hook)(void *,bool)){pollContext=context;pollHook=hook;}
    static void poll(void *);
    unsigned registered()const{return host.app_count;}
    void *root()const{return window.win;}
};
// Per-App context. The D1 convenience constructors own a one-slot shared host;
// the collection constructor borrows the sole resident host for the whole boot.
class Ap01NativeAppPlatform {
    Ap01BootPort executable;
    Ap01ManifestEntry grant{};
    char privateRoot[64]={};
    bool boundedGrant=false,validGrant=false;
    friend class Ap01NativeAppShared;
    Ap01NativeAppPlatform(uint64_t,const Ap01BootPort &,const Ap01ManifestEntry &,bool,Ap01NativeAppShared *);
    std::unique_ptr<Ap01NativeAppShared> ownedShared;
    Ap01NativeAppShared *shared=nullptr;
    uint32_t registryIndex=UINT32_MAX;
    bool uiBlocked=false;
    ap01_window appWindow{};
    Ap01PlatformApi api{};
    Ap01AppFiles files;
    Ap01AppNetwork network;
    Ap01AppBoot loader;
    char build[33]={},digest[65]={};
    void *appInstance=nullptr;
    void (*appTick)(void *)=nullptr;
    void (*appEvent)(void *,void *)=nullptr;
    std::atomic<uint32_t> heapUsed{0},heapPeak{0},stackUsed{0},taskCount{0};
    uint32_t heapLimit=0,stackLimit=0;
    bool attached=false;
    Ap01VfsOps bootIo{};
    int bootFd=-1;
    uint32_t bootBytes=0;
    AppPackageLimits bootLimits{};
    uint8_t expectedDigest[32]={};
    std::atomic<uint32_t> bootRequest{0}; // 0 absent, 1 preparing, 2 queued, 3 consumed, 4 I/O failure
    std::atomic<Ap01BootResult> bootResult{Ap01BootResult::Waiting};
    static bool readBootFile(void *,uint32_t,uint8_t *,uint32_t);
    struct alignas(8) Allocation {Ap01NativeAppPlatform *owner;uint32_t bytes;};
    static bool reserve(void *,const AppPackageView &,Ap01BootMemory &);
    static bool publish(void *,const Ap01BootMemory &,const AppPackageView &,Ap01AppEntries &);
    static bool maintenanceReady(void *);
    static bool clock(void *,uint64_t *);
    static bool yield(void *);
    static void tick(void *);
    void refreshWindow();
    static int32_t attach(void *,void *,ap01_screen_slot *,ap01_page *,uint32_t,
                          void (*)(void *,uint32_t),void (*)(void *),void (*)(void *,void *));
    static void *allocate(void *,uint32_t);
    static void *reallocate(void *,void *,uint32_t);
    static void release(void *,void *);
    static int32_t task(void *,const char *,void *(*)(void *),uint32_t,void *);
public:
    Ap01NativeAppPlatform(uint64_t boot,const Ap01BootPort &backend);
    // Collection owner supplies a validated immutable Manifest entry. This
    // context enforces that entry's ID, budgets, capabilities and port grants.
    Ap01NativeAppPlatform(uint64_t boot,const Ap01BootPort &backend,const Ap01ManifestEntry &);
    Ap01NativeAppPlatform(Ap01NativeAppShared &,const Ap01BootPort &,const Ap01ManifestEntry &);
    Ap01NativeAppPlatform(const Ap01NativeAppPlatform &)=delete;
    Ap01NativeAppPlatform &operator=(const Ap01NativeAppPlatform &)=delete;
    // UI executor; maintenance start belongs on its own worker.
    bool bindWindow(void *root,void (*stock)(void *));
    bool startMaintenance();
    // Worker stages a fixed D1 path, UI tick performs load/start after listening.
    // File stays exclusively open until load returns; no Manifest/trial switch yet.
    bool stageFile(const char *,const AppPackageLimits &);
    Ap01BootResult boot(const AppPackageReader &,const AppPackageLimits &,const uint8_t expected[32]);
    bool writes(bool allow);
    Ap01AppBoot &execution(){return loader;}
    const Ap01PlatformApi &table() const {return api;}
    uint32_t usedHeap() const {return heapUsed.load(std::memory_order_acquire);}
    uint32_t peakHeap() const {return heapPeak.load(std::memory_order_acquire);}
    uint32_t reservedStack() const {return stackUsed.load(std::memory_order_acquire);}
    static void poll(void *context){auto *s=(Ap01NativeAppPlatform *)context;if(s->shared)Ap01NativeAppShared::poll(s->shared);}
    Ap01BootResult result()const{return bootResult.load(std::memory_order_acquire);}
    static const uint32_t platformAbi[4];
};
