#pragma once
#include "native_firmware.h"
#include "native_wifi_profiles.h"
#include "native_diagnostic.h"
#include "native_http_transport.h"
#include <atomic>
#include "app_supervision.h"

#include "native_app_port.h"
struct Ap01MaintenancePort {
    void *context=nullptr;
    Ap01FirmwarePort firmware{};
    Ap01WifiProfilesPort wifiProfiles{};
    Ap01DiagnosticPort diagnostic{};
    int (*deviceCode)(void *,char out[9])=nullptr;
    // Firmware-owned installation handler; never a pointer into unloadable App code.
    Ap01HttpReply (*appUpdate)(void *,const Ap01HttpRequest &,const char *,uint64_t)=nullptr;
    void (*appStatus)(void *,Ap01SupervisorSnapshot &)=nullptr;
    bool (*enterOperation)(void *)=nullptr;
    void (*leaveOperation)(void *)=nullptr;
};
class Ap01Maintenance {
    LittleFSClass &fs;
    Ap01MaintenancePort port;
    Ap01MaintenanceBridge bridge;
    std::unique_ptr<Ap01Firmware> firmware;
    char mac[13];
    uint64_t boot;
    unsigned manualFailures=0;
    uint64_t manualRetryAt=0;
    std::atomic<bool> gate{false};
    bool operationHeld=false;
    void tickLocked(uint64_t);
    Ap01HttpReply handleLocked(const Ap01HttpRequest &,uint64_t);
    bool manualAuth(const Ap01HttpRequest &,uint64_t,Ap01HttpReply &);
public:
    Ap01Maintenance(LittleFSClass &,const Ap01MaintenancePort &,
                        const Ap01MaintenanceBridge &,const char *,uint64_t);
    bool begin(uint64_t now=0);
    bool active() const {return gate.load(std::memory_order_acquire);}
    void tick(uint64_t);
    void afterResponse(bool sent);
    Ap01HttpReply handle(const Ap01HttpRequest &,uint64_t);
};
inline bool ap01ServeMaintenanceHttp(Ap01Maintenance &service,const Ap01Stream &io,uint64_t now,uint64_t deadline,
                                       Ap01HttpWorkspace *workspace=nullptr) {
    return ap01ServeNativeHttp(&service,[](void *p,const Ap01HttpRequest &r,uint64_t n){return ((Ap01Maintenance *)p)->handle(r,n);},true,io,now,deadline,workspace);
}
