#pragma once
#include "app_platform_api.h"
#include "native_app_port.h"
#include <atomic>

// Resident bridge installed before the App exists. A single immutable binding
// is published by the business worker; maintenance never borrows C++ App state.
class Ap01AppBindingBridge {
    Ap01AppBinding binding{};
    std::atomic<bool> ready{false};
    std::atomic_flag lock=ATOMIC_FLAG_INIT;
    static int principal(void *,const char *,char [65]);
    static Ap01HttpReply pairing(void *,const Ap01HttpRequest &,uint64_t);
    static bool online(void *);
public:
    int32_t bind(const Ap01AppBinding &);
    Ap01MaintenanceBridge bridge(){return {this,principal,pairing,online,true};}
};
