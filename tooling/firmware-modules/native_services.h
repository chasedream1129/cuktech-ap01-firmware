#pragma once
#include "native_app_port.h"
#include <memory>
#include <atomic>
#include "app_supervision.h"
// Firmware-owned platform services. App supplies only pairing, identity and
// health callbacks, and observes a single availability gate.
class Ap01NativeServices {
    struct State;
    std::unique_ptr<State> state;
    std::atomic<State *> live{nullptr};
    void *updateContext=nullptr;
    Ap01HttpReply (*updateHandler)(void *,const Ap01HttpRequest &,const char *,uint64_t)=nullptr;
    void *statusContext=nullptr;
    void (*statusSnapshot)(void *,Ap01SupervisorSnapshot &)=nullptr;
    void *runtimeContext=nullptr;
    Ap01RuntimeSnapshot (*runtimeSnapshot)(void *)=nullptr;
public:
    Ap01NativeServices();
    ~Ap01NativeServices();
    bool start(const Ap01MaintenanceBridge &,uint64_t boot,void *healthContext,bool (*healthy)(void *));
    bool tryAppOperation();
    void endAppOperation();
    bool busy() const;
    bool listening() const;
    uint32_t heartbeat() const;
    void appStatus(void *context,void (*snapshot)(void *,Ap01SupervisorSnapshot &)){
        statusContext=context;statusSnapshot=snapshot;
    }
    void appRuntime(void *context,Ap01RuntimeSnapshot (*snapshot)(void *)){
        runtimeContext=context;runtimeSnapshot=snapshot;
    }
    // Configure before start, as with the status callback.
    void appUpdate(void *context,Ap01HttpReply (*handler)(void *,const Ap01HttpRequest &,const char *,uint64_t)){
        updateContext=context;updateHandler=handler;
    }
    int selectWifi(const char *);
    int wifiState() const;
    void traceMenu(int,int,int,int,int);
};
