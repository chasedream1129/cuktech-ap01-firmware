#include "native_maintenance.h"
#include "native_json.h"
#include "native_version.h"
#include <new>
#if defined(__riscv)
extern "C" const uint8_t ap01_native_manifest[256];
#endif
namespace {
bool appObservation(const Ap01HttpRequest &request) {
    return !strcmp(request.method,"GET")&&(!strcmp(request.path,"/api/app/status")||
        !strcmp(request.path,"/api/app/update/result"));
}
void imageIdentity(JsonDocument &out) {
    out["fw"] = AP01_BASE_ROM_VERSION;
#if defined(__riscv)
    char build[33]; const char *hex="0123456789abcdef";
    for (unsigned i=0;i<16;++i) {uint8_t v=ap01_native_manifest[36+i];build[2*i]=hex[v>>4];build[2*i+1]=hex[v&15];}
    build[32]=0;out["app_build"] = String(build);
    const uint8_t *p=ap01_native_manifest+12;
    out["rom_bytes"] = uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;
#else
    out["app_build"] = "host-native-port";
#endif
}
void error(Ap01HttpReply &reply, const char *mac, int status, const char *code, const char *stage, bool unknown = false, const char *action = nullptr) {
    NativeJsonAllocator allocator; JsonDocument out(&allocator);
    out["result"] = unknown ? "unknown" : "rejected";
    out["device_mac"] = mac;
    out["error"] = code; out["stage"] = stage;
    out["action"] = action ? action : unknown ? "query_original_request" : "read_device_status";
    reply.status = status; reply.bytes = "";
    if (!ap01EncodeJson(out, reply.bytes)) {
        reply.status = 503;
        reply.bytes = "{\"result\":\"unknown\",\"error\":\"reply_oom\",\"stage\":\"response\"}";
    }
}
bool encode(JsonDocument &doc, Ap01HttpReply &reply, const char *mac) {
    if (!ap01EncodeJson(doc, reply.bytes,4048)) {
        error(reply,mac, 503, "reply_limit", "response", true); return false;
    }
    return true;
}
}
Ap01Maintenance::Ap01Maintenance(LittleFSClass &storage,const Ap01MaintenancePort &p,
    const Ap01MaintenanceBridge &b,const char *identity,uint64_t bootId)
    :fs(storage),port(p),bridge(b),boot(bootId) {
    mac[0]=0;if(identity&&strlen(identity)==12)memcpy(mac,identity,13);
}
bool Ap01Maintenance::begin(uint64_t now) {
    if(!mac[0])return false;
    if(port.firmware.open) {
        firmware.reset(new(std::nothrow) Ap01Firmware(fs,port.firmware,mac));
        if(firmware)firmware->begin(now);
        gate.store(!firmware||firmware->blocksBusiness(),std::memory_order_release);
    }
    return true;
}
bool Ap01Maintenance::manualAuth(const Ap01HttpRequest &request, uint64_t now, Ap01HttpReply &reply) {
    // Maintenance has one executor. No code is cached across requests/rotation.
    if (now < manualRetryAt) {
        error(reply,mac,429,"device_code_rate_limited","manual_auth",false,"wait_30_seconds");
        return false;
    }
    char code[9] = {};
    if (!port.deviceCode || port.deviceCode(port.context, code)) {
        error(reply,mac,503,"device_code_unavailable","manual_auth",false,"open_device_code_menu");
        return false;
    }
    unsigned mismatch = 0;
    if (!request.token || strlen(request.token) != 8) mismatch = 1;
    else for (unsigned i = 0; i < 8; ++i) mismatch |= unsigned(uint8_t(code[i]) ^ uint8_t(request.token[i]));
    memset(code, 0, sizeof(code));
    if (mismatch) {
        if (++manualFailures >= 5) { manualFailures = 0; manualRetryAt = now + 30000; }
        error(reply,mac,401,"device_code","manual_auth",false,"enter_current_menu_code");
        return false;
    }
    manualFailures = 0; manualRetryAt = 0;
    return true;
}

Ap01HttpReply Ap01Maintenance::handle(const Ap01HttpRequest &request,uint64_t now) {
    bool observation=!strcmp(request.method,"GET")&&(!strcmp(request.path,"/health")||!strcmp(request.path,"/api/maintenance/status"));
    // ABI 3 pairing calls back through the coordinated VFS. Holding the same
    // non-recursive operation lock here would reject every pairing write.
    bool delegated=bridge.coordinatesWrites&&!strncmp(request.path,"/api/pairing",12);
    if(!observation&&!delegated&&port.enterOperation){
        if(operationHeld||!port.leaveOperation||!port.enterOperation(port.context)){
            Ap01HttpReply reply;error(reply,mac,409,"maintenance_busy","platform_operation");return reply;
        }
        operationHeld=true;
    }
    // App queries retain the operation lock: resolving Unknown reloads journal
    // caches. They must not advance maintenance writes just to read a receipt.
    if(!observation&&!delegated&&!appObservation(request))tickLocked(now);
    return handleLocked(request,now);
}
void Ap01Maintenance::afterResponse(bool sent){
    if(operationHeld||!port.enterOperation){if(firmware)firmware->afterResponse(sent);}
    if(operationHeld){operationHeld=false;port.leaveOperation(port.context);}
}
Ap01HttpReply Ap01Maintenance::handleLocked(const Ap01HttpRequest &request,uint64_t now) {
    Ap01HttpReply reply;
    if(!strncmp(request.path,"/api/app/",9)) {
        if(!manualAuth(request,now,reply))return reply;
        if(!appObservation(request)&&(active()||(port.firmware.busy&&port.firmware.busy(port.firmware.context)))){
            error(reply,mac,409,"maintenance_busy","app_install");return reply;
        }
        if(!port.appUpdate){error(reply,mac,501,"app_install_unavailable","maintenance_router");return reply;}
        return port.appUpdate(port.context,request,"ap01-menu-maintenance",now);
    }
    bool wifi=!strncmp(request.path,"/api/wifi/",10), diagnostic=!strncmp(request.path,"/api/diagnostic/",16);
    if(wifi||diagnostic) {
        if(!manualAuth(request,now,reply))return reply;
        return wifi?ap01WifiProfilesHttp(port.wifiProfiles,request,mac):
                    ap01DiagnosticHttp(port.diagnostic,request,mac,boot);
    }
    if(!strncmp(request.path,"/api/pairing",12)) {
        if(bridge.pairing)return bridge.pairing(bridge.context,request,now);
        error(reply,mac,503,"application_unavailable","pairing");return reply;
    }
    bool local=(!strncmp(request.path,"/api/firmware/",14)||!strcmp(request.path,"/health")||
                !strcmp(request.path,"/api/maintenance/status"))&&(!request.token||strlen(request.token)!=32);
    char principal[65]="ap01-menu-maintenance";
    if(local) {if(!manualAuth(request,now,reply))return reply;}
    else {
        int status=bridge.principal?bridge.principal(bridge.context,request.token,principal):401;
        if(status!=200){error(reply,mac,status,status==401?"unauthorized":"maintenance_busy",status==401?"maintenance_auth":"bindings");return reply;}
    }
    if(!strncmp(request.path,"/api/firmware/",14)) {
        if(!firmware){error(reply,mac,port.firmware.open?503:501,"firmware_port_unavailable","maintenance_router");return reply;}
        bool start=(!strcmp(request.path,"/api/firmware/begin")||!strcmp(request.path,"/api/firmware/switch"))&&!strcmp(request.method,"POST");
        if(start)gate.store(true,std::memory_order_release);
        reply=firmware->handle(request,principal,now);
        gate.store(firmware->blocksBusiness(),std::memory_order_release);return reply;
    }
    if(!strcmp(request.method,"GET")&&(!strcmp(request.path,"/health")||!strcmp(request.path,"/api/maintenance/status"))) {
        NativeJsonAllocator allocator;JsonDocument out(&allocator);
        out["device_mac"]=mac;out["fw_target"]=AP01_FIRMWARE_TARGET;out["boot_id"]=boot;imageIdentity(out);
        out["service"]="ap01-maintenance";out["http_port"]=18080;
        if(port.firmware.progress&&!strcmp(request.path,"/api/maintenance/status"))
            out["update_drawn_phase"]=unsigned(port.firmware.progress->drawn.load(std::memory_order_relaxed));
        Ap01SupervisorSnapshot appStatus{};
        if(port.appStatus){
            port.appStatus(port.context,appStatus);
            out["business_online"]=appStatus.state==Ap01SupervisorState::Healthy&&!active();
        }else {
            out["business_online"]=bridge.online&&bridge.online(bridge.context)&&!active();
        }
        out["firmware_ota"]=firmware&&firmware->available()?"chunked-v1":"unavailable";
        out["firmware_update_policy"]="sequential_with_traditional_ota";
        if(port.appStatus){
            const auto &status=appStatus;
            auto runtime=out["app_runtime"].to<JsonObject>();
            const char *states[]={"starting","healthy","window_absent","fault"};
            const char *faults[]={"none","boot_failed","startup_timeout","maintenance_stale","ui_stale","app_failed","app_timeout","worker_failed"};
            runtime["state"]=uint32_t(status.state)<4?states[uint32_t(status.state)]:"unknown";
            runtime["update_hold"]=status.updateHold;
            runtime["fault_health"]=status.fault_health;
            runtime["fault"]=uint32_t(status.fault)<8?faults[uint32_t(status.fault)]:"unknown";
            runtime["app_index"]=status.app_index;runtime["sampled_at_ms"]=status.sampled_at;
            auto health=runtime["health"].to<JsonArray>();
            for(unsigned i=0;i<status.count&&i<AP01_MANIFEST_APPS;++i)health.add(status.health[i]);
            const char *reboots[]={"idle","pending","invoked","failed"};
            auto reboot=uint32_t(status.reboot);
            runtime["automatic_reboot"]=status.reboot==Ap01RebootState::Pending||status.reboot==Ap01RebootState::Invoked;
            runtime["reboot_state"]=reboot<4?reboots[reboot]:"unknown";
            const char *journals[]={"ok","empty","invalid","corrupt","io","unknown","legacy","unsupported"};
            runtime["journal_result"]=status.journal_result<8?journals[status.journal_result]:"not_loaded";
            runtime["journal_phase"]=status.journal_phase;
        }
        reply.status=200;encode(out,reply,mac);return reply;
    }
    error(reply,mac,404,"unsupported_endpoint","maintenance_router");return reply;
}
void Ap01Maintenance::tick(uint64_t now) {
    if(port.enterOperation){
        if(operationHeld||!port.leaveOperation||!port.enterOperation(port.context))return;
        tickLocked(now);port.leaveOperation(port.context);return;
    }
    tickLocked(now);
}
void Ap01Maintenance::tickLocked(uint64_t now) {
    if(firmware){firmware->tick(now);gate.store(firmware->blocksBusiness(),std::memory_order_release);}
}
