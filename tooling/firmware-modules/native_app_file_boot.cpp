#include "native_app_file_boot.h"
#include "native_io.h"
#include <string.h>
Ap01NativeAppFileBoot::Ap01NativeAppFileBoot(uint64_t boot,const Ap01VfsOps &io,const Ap01BootPort &backend,
    const Ap01ManifestLimits &budget,uint32_t staging):files(io),apps(boot,files.packages(),backend),limits(budget),stagingBytes(staging){
    // Explicitly charge the maximum staging allocation against the same RAM cap.
    if(UINT64_MAX-limits.resident_bytes<stagingBytes)limits.resident_bytes=UINT64_MAX;
    else limits.resident_bytes+=stagingBytes;
    apps.shared().onPoll(this,poll);
    apps.shared().appStatus(this,[](void *p,Ap01SupervisorSnapshot &out){out=((Ap01NativeAppFileBoot *)p)->status();});
    apps.shared().appRuntime(this,[](void *p){return ((Ap01NativeAppFileBoot *)p)->runtime();});
}
bool Ap01NativeAppFileBoot::stage(const char *path,const uint8_t *expected){
    if(!apps.shared().listening())return false;
    uint32_t empty=0;if(!phase.compare_exchange_strong(empty,1,std::memory_order_acq_rel))return false;
    auto result=files.stage(path,expected,limits,stagingBytes);ioResult.store(result,std::memory_order_release);
    if(result!=Ap01SetFilesResult::Ready){files.discard();phase.store(4,std::memory_order_release);return false;}
    phase.store(2,std::memory_order_release);return true;
}
Ap01SetSelection Ap01NativeAppFileBoot::stageSelected(Ap01SetSelector &selector){
    if(!apps.shared().listening())return {};
    uint32_t empty=0;if(!phase.compare_exchange_strong(empty,1,std::memory_order_acq_rel))return {};
    auto selected=selector.select(this,[](void *p,const uint8_t *digest,uint64_t version){
        auto &s=*(Ap01NativeAppFileBoot *)p;
        char path[112]="/resource/app-store/manifests/";
        constexpr unsigned prefix=sizeof("/resource/app-store/manifests/")-1;
        const char *hex="0123456789abcdef";
        for(unsigned i=0;i<32;++i){path[prefix+2*i]=hex[digest[i]>>4];path[prefix+2*i+1]=hex[digest[i]&15];}
        memcpy(path+prefix+64,".amf",5);
        auto result=s.files.stage(path,digest,s.limits,s.stagingBytes);
        if(result==Ap01SetFilesResult::Ready&&s.files.version()!=version)result=Ap01SetFilesResult::Identity;
        s.ioResult.store(result,std::memory_order_release);
        return result==Ap01SetFilesResult::Ready;
    });
    if(selected.mode==Ap01SetBootMode::Maintenance){
        files.discard();phase.store(4,std::memory_order_release);
    }else if(!selected.version){
        selector.beginObservation(uint32_t(ap01_native::nowMs()));
        files.discard();bootResult.store(Ap01AppSetResult::Started,std::memory_order_release);
        phase.store(3,std::memory_order_release);
    }else{
        selector.beginObservation(uint32_t(ap01_native::nowMs()));
        phase.store(2,std::memory_order_release);
    }
    return selected;
}
Ap01SetHealthDecision Ap01NativeAppFileBoot::healthSelected(Ap01SetSelector &selector,uint32_t now){
    auto snapshot=supervisor.snapshot();
    bool healthy=snapshot.state==Ap01SupervisorState::Healthy;
    auto decision=selector.observe(now,healthy,snapshot.state==Ap01SupervisorState::Fault);
    // A stale display alone may preserve an already approved write lease.
    // Only a fresh healthy sample may open a closed or previously held gate.
    if(decision==Ap01SetHealthDecision::Approved&&snapshot.fault==Ap01SupervisorFault::UiStale)
        return decision;
    if(decision==Ap01SetHealthDecision::Approved&&healthy){
        supervisor.allowUiRecovery();
        auto &gate=apps.shared().transactionGate();
        if(snapshot.count&&!gate.held()&&!gate.writable()&&!apps.writes(true))return Ap01SetHealthDecision::Maintenance;
    }else{
        apps.writes(false);
        if(decision==Ap01SetHealthDecision::Approved)return Ap01SetHealthDecision::Maintenance;
    }
    return decision;
}
Ap01RuntimeSnapshot Ap01NativeAppFileBoot::runtime(){
    Ap01RuntimeSnapshot out;out.health=status();
    auto result=bootResult.load(std::memory_order_acquire);
    out.attempted=result!=Ap01AppSetResult::Waiting||phase.load(std::memory_order_acquire)==4;
    if(result==Ap01AppSetResult::Waiting)return out;
    // No mutable loader field is read before the UI publishes its result.
    auto &execution=apps.execution();out.started=execution.startedCount();
    out.complete=result==Ap01AppSetResult::Started;out.failed=execution.failedIndex();
    if(out.started||out.complete)out.manifest=&execution.selection();
    return out;
}
Ap01SupervisorSnapshot Ap01NativeAppFileBoot::status(){
    auto out=supervisor.snapshot();out.updateHold=apps.shared().transactionGate().held();out.reboot=reboot.state(uint32_t(ap01_native::nowMs()));
    uint32_t journal=journalSnapshot.load(std::memory_order_acquire);
    out.journal_result=journal&255;out.journal_phase=journal>>8;return out;
}
void Ap01NativeAppFileBoot::poll(void *p,bool afterApps){
    auto &s=*(Ap01NativeAppFileBoot *)p;
    if(!afterApps&&s.phase.load(std::memory_order_acquire)==2){
        auto result=s.apps.boot(s.files.reader(),s.files.digest(),s.limits);
        s.bootResult.store(result,std::memory_order_release);
        if(result!=Ap01AppSetResult::Waiting){s.files.discard();s.phase.store(3,std::memory_order_release);}
    }
    if(afterApps&&s.bootResult.load(std::memory_order_acquire)==Ap01AppSetResult::Started){
        int32_t values[AP01_MANIFEST_APPS]{};s.apps.execution().health(values);
        s.supervisor.publish(uint32_t(ap01_native::nowMs()),values,s.apps.execution().selection().count);
    }
}
void Ap01NativeAppFileBoot::monitor(uint32_t now){
    auto result=bootResult.load(std::memory_order_acquire);
    int boot=phase.load(std::memory_order_acquire)==4?-1:result==Ap01AppSetResult::Waiting?0:
             result==Ap01AppSetResult::Started?1:-1;
    supervisor.tick(now,boot,apps.shared().listening(),apps.shared().maintenanceBeat(),apps.shared().attachedWindow());
}
