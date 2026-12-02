#include "app_set_selection.h"
#include <string.h>
namespace {using P=Ap01SetPhase;using M=Ap01SetBootMode;}
bool Ap01SetSelector::persist(Ap01SetRecord &r,P phase,uint32_t error){
    r.phase=phase;if(error&&!r.error)r.error=error;
    return journal.save(r)==Ap01SetJournalResult::Ok;
}
Ap01SetSelection Ap01SetSelector::select(void *context,Check check){
    Ap01SetSelection out{};
    if(attempted)return out;
    attempted=true;
    if(!boot||!check||!journal.writable()||!journal.current())return out;
    auto r=*journal.current();bool candidate=false,rollback=false;
    switch(r.phase){
    case P::Receiving:case P::Ready:case P::Cancelled:case P::FailedRolledBack:break;
    case P::Succeeded:candidate=true;break;
    case P::SwitchPending:
        // New boot identity must not alias an already consumed execution.
        if(!check(context,r.newDigest,r.newVersion)){
            persist(r,P::RecoveryRequired,1);return out;
        }else{
            r.trialStarts=1;r.trialBoot=boot;
            if(!persist(r,P::TrialStarted))return out;
            candidate=true;mode=M::Trial;
        }
        break;
    case P::TrialStarted:
        if(r.trialBoot==boot)return out;
        r.cleanupPending=1;persist(r,P::RecoveryRequired,2);return out;
    case P::RollbackPending:
        if(r.trialBoot==boot)return out;
        rollback=true;break;
    case P::RollbackStarted:
        if(r.rollbackBoot!=boot)persist(r,P::RecoveryRequired,3);
        return out;
    case P::RecoveryRequired:return out;
    }
    const uint8_t *digest=candidate?r.newDigest:r.oldDigest;
    uint64_t version=candidate?r.newVersion:r.oldVersion;
    // Trial was preflighted above. Empty initial collection requires no file.
    if(mode!=M::Trial&&version&&!check(context,digest,version)){
        // Stable-set failure cannot use a candidate implicitly.
        if(r.phase!=P::Succeeded&&r.phase!=P::FailedRolledBack&&r.phase!=P::Cancelled)
            persist(r,P::RecoveryRequired,4);
        return out;
    }
    if(rollback){
        r.rollbackStarts=1;r.rollbackBoot=boot;
        if(!persist(r,P::RollbackStarted))return out;
        mode=M::Rollback;
    }else if(mode!=M::Trial)mode=version?M::Stable:M::Empty;
    out.mode=mode;out.version=version;memcpy(out.digest,digest,32);authorized=true;return out;
}
bool Ap01SetSelector::accept(){
    if(!authorized||!journal.current())return false;
    auto r=*journal.current();
    if(mode==M::Trial){
        if(r.phase!=P::TrialStarted||r.trialBoot!=boot)return false;
        r.cleanupPending=1;if(!persist(r,P::Succeeded))return false;
    }else if(mode==M::Rollback){
        if(r.phase!=P::RollbackStarted||r.rollbackBoot!=boot)return false;
        r.cleanupPending=1;if(!persist(r,P::FailedRolledBack))return false;
    }else return mode==M::Stable||mode==M::Empty;
    mode=M::Stable;return true;
}
void Ap01SetSelector::failed(uint32_t error){
    if(!authorized||!error||!journal.current())return;
    authorized=false;auto r=*journal.current();
    if(mode==M::Trial&&r.phase==P::TrialStarted&&r.trialBoot==boot){
        r.cleanupPending=1;
        persist(r,P::RecoveryRequired,error);
    }else if(mode==M::Rollback&&r.phase==P::RollbackStarted&&r.rollbackBoot==boot)
        persist(r,P::RecoveryRequired,error);
}
void Ap01SetSelector::beginObservation(uint32_t now){
    if(observing||!authorized)return;
    observing=true;startedAt=now;
}
Ap01SetHealthDecision Ap01SetSelector::observe(uint32_t now,bool healthy,bool fault){
    using D=Ap01SetHealthDecision;
    if(!observing)return D::Maintenance;
    if(decision!=D::Waiting)return decision;
    // A stable set was accepted on an earlier boot. Its supervisor still
    // enforces startup timeouts and reports faults while we wait for health.
    const bool stableRestart=mode==M::Stable;
    if(fault||(!stableRestart&&uint32_t(now-startedAt)>=AP01_APP_STARTUP_MS)){
        failed(fault?5:6);decision=D::Maintenance;
    }else if(healthy)decision=accept()?D::Approved:D::Maintenance;
    return decision;
}
