#pragma once
#include "native_wifi_profiles.h"
#include <atomic>
#include <memory>
// Owned by Runtime. UI only enqueues an SSID; the maintenance executor owns I/O.
struct Ap01WifiSwitchPort {
    void *context=nullptr;
    Ap01WifiProfilesPort profiles{};
    int (*apply)(void *, const Ap01WifiProfile &, bool persistent)=nullptr;
    bool (*online)(void *, const char *)=nullptr;
    // Save/remove an encrypted, verified old-network journal; recover is read-only.
    int (*journal)(void *, const Ap01WifiProfile *)=nullptr;
    int (*recover)(void *, Ap01WifiProfile &)=nullptr;
    void (*trace)(void *,int stage,int result,int state)=nullptr;
};
class Ap01WifiSwitch {
public:
    enum State {Idle, Queued, Connecting, Saving, Restoring, Connected, Failed, RecoveryFailed, Unavailable, ResultUnknown};
    enum Stage {Recover=1,Profiles,Current,Blocked,Trial,Online,JournalSave,Persist,JournalClear,Restore,TargetTimeout,RestoreTimeout,Finished,Requested};
private:
    static const uint32_t budget[2];
    struct Attempt {char ssid[33]={};Ap01WifiProfile previous,target;};
    Ap01WifiSwitchPort port;
    std::atomic<State> phase{Unavailable};
    std::atomic<Attempt *> pending{nullptr};
    std::atomic<uint32_t> submitted{0};
    std::unique_ptr<Attempt> active;
    uint64_t deadline=0;
    bool journaled=false;
    void trace(int stage,int result=0) {if(port.trace)port.trace(port.context,stage,result,int(state()));}
    void finish(State);
    void rollback(uint64_t);
public:
    explicit Ap01WifiSwitch(Ap01WifiSwitchPort p):port(p){}
    ~Ap01WifiSwitch();
    void begin(uint64_t); // Before accepting work; recover interrupted two-key commits.
    int request(const char *ssid,uint32_t now=0); // 0 accepted, negative errno; no driver/PSM calls.
    void tick(uint64_t);
    State state() const {return phase.load(std::memory_order_acquire);}
    State feedback(uint32_t now) const {return busy()&&uint32_t(now-submitted.load(std::memory_order_acquire))>100000?ResultUnknown:state();}
    bool busy() const {auto s=state();return s==Queued||s==Connecting||s==Saving||s==Restoring;}
};
Ap01WifiSwitchPort ap01WifiSwitchNativePort(void *,bool (*)(void *));
// UI-facing functions resolve the live Runtime through its existing LVGL timer.
extern "C" int ap01WifiSelect(const char *ssid);
extern "C" int ap01WifiSelectionState();
