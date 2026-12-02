#include "app_set_service.h"
#include "native_json.h"
#include <string.h>
#include <new>
namespace {
using P=Ap01SetPhase;
using UI=Ap01UpdatePhase;
void hex(const uint8_t *bytes,unsigned n,char *out){const char *digits="0123456789abcdef";
    for(unsigned i=0;i<n;++i){out[2*i]=digits[bytes[i]>>4];out[2*i+1]=digits[bytes[i]&15];}out[2*n]=0;}
void manifestPath(const uint8_t *digest,char *out){strcpy(out,"/resource/app-store/manifests/");unsigned n=strlen(out);hex(digest,32,out+n);memcpy(out+n+64,".amf",sizeof(".amf"));}
bool terminal(P p){return p==P::Succeeded||p==P::FailedRolledBack||p==P::Cancelled||p==P::RecoveryRequired;}
}
AppPackageReader Ap01SetService::ManifestFile::reader(){return {this,size,[](void *p,uint32_t at,uint8_t *out,uint32_t n){auto &s=*(ManifestFile*)p;
    if(at>s.size||n>s.size-at)return false;
    memcpy(out,s.bytes+at,n);return true;}};}
Ap01SetService::Ap01SetService(const Ap01VfsOps &v,Ap01SetJournal &j,Ap01AppWriteGate &g,Ap01AppReboot &r,
    const Ap01ManifestLimits &l,const uint8_t address[6],uint64_t bootId,uint64_t maintenanceReserve)
    :io(v),journal(j),gate(g),reboot(r),limits(l),boot(bootId),reserve(maintenanceReserve){
    memcpy(mac,address,6);hex(mac,6,device);for(auto &c:device)if(c>='a'&&c<='f')c=char(c-'a'+'A');
}
bool Ap01SetService::readManifest(std::unique_ptr<ManifestFile> &out,const uint8_t *digest,uint64_t version){
    if(!version){out.reset();return true;}
    if(out&&out->parsed.sequence==version&&!memcmp(out->parsed.digest,digest,32))return true;
    if(!io.open||!io.size||!io.read||!io.close)return false;
    out.reset(new(std::nothrow) ManifestFile);if(!out)return false;
    char path[112];manifestPath(digest,path);int fd=io.open(io.context,path,0);if(fd<0){out.reset();return false;}
    int32_t size=io.size(io.context,fd);bool okay=size>=64&&size<=3584;
    uint32_t at=0;
    while(okay&&at<uint32_t(size)){uint32_t n=uint32_t(size)-at;if(n>1024)n=1024;
        int got=io.read(io.context,fd,out->bytes+at,n);if(got<=0||uint32_t(got)>n)okay=false;else at+=uint32_t(got);}
    if(io.close(io.context,fd))okay=false;
    out->size=at;
    okay=okay&&ap01ReadManifest(out->reader(),limits,out->parsed)==Ap01ManifestError::Ok&&
        out->parsed.sequence==version&&!memcmp(out->parsed.digest,digest,32);
    if(!okay)out.reset();
    return okay;
}
bool Ap01SetService::hydrate(){
    const auto *r=journal.current();if(!r)return false;
    if(!readManifest(previous,r->oldDigest,r->oldVersion)||!readManifest(candidate,r->newDigest,r->newVersion))return false;
    if(!download)download.reset(new(std::nothrow) Ap01SetDownload(io,journal,candidate->parsed));
    return bool(download);
}
void Ap01SetService::publish(UI phase,unsigned index,const char *error){
    const auto *r=journal.current();
    if(!progress||!r)return;
    displayedPhase=r->phase;
    char transaction[33],name[80]{};
    hex(r->transaction,16,transaction);
    unsigned count=0,ordinal=0;
    uint32_t received=0;
    for(unsigned i=0;i<8;++i)if(r->changedMask&(1u<<i)){
        ++count;
        received+=r->received[i];
        if(index==8&&((phase==UI::Uploading&&!(r->readyMask&(1u<<i)))||r->changedMask==(1u<<i)))index=i;
        if(index==i)ordinal=count;
    }
    if(candidate&&index<candidate->parsed.count&&ordinal){
        const auto &entry=candidate->parsed.entries[index];
        snprintf(name,sizeof(name),"%s %s",entry.id,entry.version);
    }
    // Removed IDs exist only in the previous manifest, including after reboot.
    auto kind=Ap01UpdateKind::App;
    if(!r->changedMask&&candidate&&previous){
        for(unsigned i=0;i<previous->parsed.count;++i){
            const auto &old=previous->parsed.entries[i];
            unsigned j=0;
            while(j<candidate->parsed.count&&strcmp(old.id,candidate->parsed.entries[j].id))++j;
            if(j!=candidate->parsed.count)continue;
            kind=Ap01UpdateKind::Uninstall;
            if(!count)snprintf(name,sizeof(name),"%s %s",old.id,old.version);
            ++count;
        }
    }
    progress->publish(kind,phase,transaction,name,received,uint32_t(r->changedBytes),ordinal,count,error);
}
void Ap01SetService::unknown(const uint8_t transaction[16]){
    frozen=true;
    if(!progress)return;
    const auto *r=journal.current();
    if(r&&!memcmp(r->transaction,transaction,16)){publish(UI::Unknown);return;}
    char id[33];hex(transaction,16,id);
    progress->publish(Ap01UpdateKind::App,UI::Unknown,id);
}
void Ap01SetService::syncProgress(){
    const auto *r=journal.current();
    if(!progress||!r||r->phase==displayedPhase)return;
    // A finished receipt survives ordinary boots. Only resume a live operation.
    if(displayedPhase==P{}&&terminal(r->phase)&&r->phase!=P::RecoveryRequired&&!r->cleanupPending){
        displayedPhase=r->phase;
        return;
    }
    if(!candidate)readManifest(candidate,r->newDigest,r->newVersion);
    if(!r->changedMask&&!previous)readManifest(previous,r->oldDigest,r->oldVersion);
    switch(r->phase){
    case P::Receiving:publish(r->changedMask==r->readyMask?UI::Ready:UI::Uploading);break;
    case P::Ready:publish(UI::Ready);break;
    case P::SwitchPending:case P::RollbackPending:publish(UI::Rebooting);break;
    case P::TrialStarted:publish(UI::Trial);break;
    case P::RollbackStarted:publish(UI::RollingBack);break;
    case P::Succeeded:publish(UI::Succeeded);break;
    case P::FailedRolledBack:publish(UI::RolledBack);break;
    case P::RecoveryRequired:publish(UI::Failed,8,"recovery_required");break;
    case P::Cancelled:publish(UI::Cancelled);break;
    }
}
void Ap01SetService::tick(uint32_t now){
    if(frozen||!journal.writable())return;
    syncProgress();
    const auto *r=journal.current();
    if(!rebootFailureShown&&r&&(r->phase==P::SwitchPending||r->phase==P::RollbackPending)&&
       reboot.state(now)==Ap01RebootState::Failed){
        publish(UI::Failed,8,"reboot_failed");rebootFailureShown=true;
    }
    if(!r||(r->phase!=P::Succeeded&&r->phase!=P::FailedRolledBack&&r->phase!=P::Cancelled&&r->phase!=P::RecoveryRequired))return;
    if(!r->cleanupPending){gate.hold(false);return;}
    if(cleanupAttempted&&uint32_t(now-cleanupAt)<1000)return;
    cleanupAttempted=true;cleanupAt=now;
    // Do not allocate a downloader for terminal transactions. Recovered cleanup
    // needs both immutable Manifests, including when the selected set is empty.
    if(!readManifest(previous,r->oldDigest,r->oldVersion)||!readManifest(candidate,r->newDigest,r->newVersion))return;
    auto result=ap01CleanupSet(journal,io,previous?&previous->parsed:nullptr,candidate->parsed);
    if(result==Ap01SetCleanupResult::Unknown)unknown(r->transaction);
    if(result==Ap01SetCleanupResult::Ok)gate.hold(false);
}
Ap01HttpReply Ap01SetService::reply(int status,const char *error,bool disclose,bool storage){
    NativeJsonAllocator allocator;JsonDocument doc(&allocator);
    doc["protocol"]=3;doc["device_mac"]=device;doc["boot_id"]=boot;doc["error_code"]=error;
    doc["next_action"]=frozen||!journal.writable()?"query_original_operation":status>=400?"read_status":"query_result";
    doc["chunk_max"]=1024;doc["manifest_max"]=3584;doc["app_max"]=limits.apps;
    auto budget=doc["limits"].to<JsonObject>();
    budget["package_bytes"]=limits.package_bytes;budget["image_bytes"]=limits.image_bytes;
    budget["heap_bytes"]=limits.heap_bytes;budget["stack_bytes"]=limits.stack_bytes;
    budget["tasks"]=limits.tasks;budget["pages"]=limits.pages;budget["capabilities"]=limits.capabilities;
    budget["ram_bytes"]=limits.ram_bytes;budget["resident_bytes"]=limits.resident_bytes;
    doc["storage_reserve"]=reserve;
    if(storage){
        uint64_t total=0,used=0;
        auto space=doc["storage"].to<JsonObject>();space["path"]="/resource";
        bool valid=io.statfs&&!io.statfs(io.context,"/resource",&total,&used)&&used<=total;
        space["available"]=valid;
        if(valid){space["total_bytes"]=total;space["used_bytes"]=used;space["free_bytes"]=total-used;}
    }
    doc["runtime_reporting"]=bool(runtimeSnapshot);
    if(runtimeSnapshot){
        auto snapshot=runtimeSnapshot(runtimeContext);auto runtime=doc["runtime"].to<JsonObject>();
        runtime["boot_state"]=snapshot.complete?"started":snapshot.started?"partial_failed":snapshot.attempted?"failed":"pending";
        runtime["complete"]=snapshot.complete;runtime["started_count"]=snapshot.started;
        if(snapshot.failed!=UINT32_MAX)runtime["failed_index"]=snapshot.failed;
        const char *states[]={"starting","healthy","window_absent","fault"};
        runtime["health_state"]=states[unsigned(snapshot.health.state)<4?unsigned(snapshot.health.state):3];
        runtime["write_permission"]=gate.held()?"update_hold":gate.writable()?"writable":"platform_readonly";
        runtime["fault_health"]=snapshot.health.fault_health;
        runtime["fault"]=unsigned(snapshot.health.fault);runtime["sampled_at"]=snapshot.health.sampled_at;
        auto running=runtime["running"].to<JsonArray>();
        if(snapshot.manifest){const auto &m=*snapshot.manifest;char digest[65];hex(m.digest,32,digest);
            runtime["manifest"]=String(digest);runtime["version"]=m.sequence;
            for(unsigned n=0;n<snapshot.started&&n<m.count&&n<8;++n){unsigned i=m.order[n];if(i>=m.count||i>=8)break;
                const auto &entry=m.entries[i];auto app=running.add<JsonObject>();
                app["index"]=i;app["app_id"]=entry.id;app["version"]=entry.version;
                hex(entry.digest,32,digest);app["digest"]=String(digest);
                if(i<snapshot.health.count)app["health"]=snapshot.health.health[i];else app["health"]=nullptr;
            }
        }
    }
    const auto *r=disclose?journal.current():nullptr;
    const char *phases[]={"idle","receiving","ready","switch_pending","trial_started","rollback_pending","rollback_started","succeeded","failed_rolled_back","recovery_required","cancelled"};
    doc["phase"]=frozen||!journal.writable()?"unknown":r&&unsigned(r->phase)<11?phases[unsigned(r->phase)]:"idle";
    if(r){char text[65];hex(r->transaction,16,text);doc["operation_id"]=String(text);
        hex(r->oldDigest,32,text);doc["old_manifest"]=String(text);hex(r->newDigest,32,text);doc["candidate_manifest"]=String(text);
        doc["old_version"]=r->oldVersion;doc["candidate_version"]=r->newVersion;doc["sequence"]=r->sequence;
        doc["changed_mask"]=r->changedMask;doc["ready_mask"]=r->readyMask;doc["cleanup_pending"]=bool(r->cleanupPending);
        doc["trial_boot_id"]=r->trialBoot;doc["rollback_boot_id"]=r->rollbackBoot;
        auto received=doc["received"].to<JsonArray>();for(auto n:r->received)received.add(n);
    }
    Ap01HttpReply out;out.status=status;
    if(!ap01EncodeJson(doc,out.bytes)){out.status=503;out.bytes="{\"error_code\":\"reply_oom\",\"next_action\":\"query_original_operation\"}";}
    return out;
}
Ap01HttpReply Ap01SetService::handle(const Ap01HttpRequest &request,const char *principal,uint32_t now){
    if(!principal||!*principal||strlen(principal)>64)return reply(401,"unauthorized",false);
    Ap01SetHttpCommand command;int parsed=ap01ParseSetHttp(request,device,command);
    if(parsed!=200)return reply(parsed,"request_syntax",false);
    using A=Ap01SetHttpAction;
    const auto *r=journal.current();
    if(r&&strcmp(r->principal,principal))return reply(command.action==A::Status?200:404,"receipt_not_found",false);
    bool observe=command.action==A::Status||command.action==A::Result;
    if(observe&&(frozen||!journal.writable())){
        auto loaded=journal.load();if(loaded!=Ap01SetJournalResult::Ok&&loaded!=Ap01SetJournalResult::Empty)return reply(503,"journal_unresolved",false);
        download.reset();previous.reset();candidate.reset();frozen=false;r=journal.current();
        if(r&&strcmp(r->principal,principal))return reply(404,"receipt_not_found",false);
        displayedPhase=P{};syncProgress();
    }
    if(frozen||!journal.writable())return reply(503,"operation_unknown");
    if(command.action==A::Status)return reply(200,"",true,true);
    if(command.action!=A::Begin&&(!r||memcmp(command.transaction,r->transaction,16)))return reply(404,"receipt_expired",false);
    if(command.action==A::Result)return reply(terminal(r->phase)?200:202,"");
    if(command.action==A::RetryRollback){
        // A durable save may have lost its ACK before reboot.request().
        // Only re-arm for this exact adjacent receipt; never rewrite it.
        if(r->phase==P::RollbackPending&&r->sequence-1==command.expectedSequence){
            if(!gate.hold(true))return reply(409,"write_drain_pending");
            reboot.request(now);
            return reply(reboot.state(now)==Ap01RebootState::Failed?503:202,"");
        }
        if(r->phase!=P::RecoveryRequired||!r->rollbackStarts||r->sequence!=command.expectedSequence)
            return reply(409,"recovery_receipt_changed");
        if(r->oldVersion){
            char path[112];manifestPath(r->oldDigest,path);
            std::unique_ptr<Ap01AppSetFiles> files(new(std::nothrow) Ap01AppSetFiles(io));
            if(!files||files->stage(path,r->oldDigest,limits,1u<<22)!=Ap01SetFilesResult::Ready||
               files->version()!=r->oldVersion)return reply(409,"rollback_preflight");
        }
        if(!gate.hold(true))return reply(409,"write_drain_pending");
        auto next=*r;
        next.phase=P::RollbackPending;next.rollbackBoot=0;next.rollbackStarts=0;next.cleanupPending=0;
        auto saved=journal.save(next);
        if(saved!=Ap01SetJournalResult::Ok){
            if(saved==Ap01SetJournalResult::Unknown)unknown(command.transaction);
            return reply(503,"rollback_journal");
        }
        reboot.request(now);syncProgress();
        return reply(202,"");
    }
    if(command.action==A::Begin){
        uint8_t active[32]{};uint64_t version=0;bool replay=r&&!memcmp(r->transaction,command.transaction,16);
        if(r){bool selectedNew=!replay&&r->phase==P::Succeeded;memcpy(active,selectedNew?r->newDigest:r->oldDigest,32);version=selectedNew?r->newVersion:r->oldVersion;}
        if(memcmp(command.expected,active,32)||command.expectedVersion!=version)return reply(409,"current_conflict");
        std::unique_ptr<ManifestFile> proposedOld,proposed(new(std::nothrow) ManifestFile);
        if(!proposed)return reply(503,"memory");
        if(!readManifest(proposedOld,active,version))return reply(503,"manifest_read");
        proposed->size=command.length;memcpy(proposed->bytes,command.bytes,command.length);
        AppPackageReader old{};if(proposedOld)old=proposedOld->reader();Ap01SetRecord plan;
        auto result=ap01BeginSet(journal,io,proposedOld?&old:nullptr,proposed->reader(),limits,command.transaction,mac,principal,reserve,proposed->parsed,plan);
        using B=Ap01SetBeginResult;
        if(result==B::Unknown)unknown(command.transaction);
        if(result==B::New){
            download.reset();commit.reset();cleanupAttempted=false;rebootFailureShown=false;
            previous=std::move(proposedOld);candidate=std::move(proposed);
            publish(plan.changedMask?UI::Uploading:UI::Ready);
        } // Replay and rejection must preserve the original drain deadline and downloader.
        return reply(result==B::New||result==B::Replay?200:result==B::Unknown||result==B::Storage?503:result==B::Space?507:409,
            result==B::New||result==B::Replay?"":result==B::Space?"storage_space":result==B::Unknown?"operation_unknown":"begin_rejected");
    }
    if(!commit||memcmp(commitTransaction,r->transaction,16)){
        commit.reset(new(std::nothrow) Ap01SetCommit(journal,gate,reboot));
        if(!commit)return reply(503,"memory");
        memcpy(commitTransaction,r->transaction,16);
    }
    if(command.action!=A::Cancel&&!hydrate())return reply(503,"manifest_read");
    if(command.action==A::Chunk||command.action==A::Ready){
        bool changed=command.index<8&&(r->changedMask&(1u<<command.index));
        bool ready=changed&&(r->readyMask&(1u<<command.index));
        bool verifying=command.action==A::Ready&&changed&&!ready&&r->phase==P::Receiving;
        if(verifying)publish(UI::Verifying,command.index);
        auto oldReceived=changed?r->received[command.index]:0;
        auto result=command.action==A::Chunk?download->chunk(command.transaction,command.index,command.offset,command.bytes,command.length):download->ready(command.transaction,command.index);
        using D=Ap01SetDownloadResult;if(result==D::Unknown)unknown(command.transaction);
        if(result==D::Ok&&command.action==A::Chunk&&journal.current()->received[command.index]!=oldReceived)
            publish(UI::Uploading,command.index);
        else if(result==D::Ok&&verifying&&journal.current()->readyMask==journal.current()->changedMask)
            publish(UI::Ready);
        else if(verifying&&result!=D::Ok&&result!=D::Unknown)publish(UI::Failed,command.index,"package_rejected");
        else if(result==D::Storage)publish(UI::Failed,command.index,"storage");
        return reply(result==D::Ok?200:result==D::Unknown||result==D::Storage?503:409,result==D::Ok?"":result==D::Unknown?"operation_unknown":"package_rejected");
    }
    Ap01SetCommitResult result;
    if(command.action==A::Cancel)result=commit->cancel(command.transaction,now);
    else {
        auto files=std::unique_ptr<Ap01AppSetFiles>(new(std::nothrow) Ap01AppSetFiles(io));if(!files)return reply(503,"memory");
        char path[112];manifestPath(r->newDigest,path);
        if((r->phase==P::Receiving||r->phase==P::Ready)&&r->readyMask==r->changedMask)publish(UI::Installing);
        if(files->stage(path,r->newDigest,limits,1u<<22)!=Ap01SetFilesResult::Ready){
            publish(UI::Failed,8,"collection_preflight");return reply(409,"collection_preflight");
        }
        result=commit->commit(command.transaction,r->oldDigest,r->oldVersion,candidate->parsed,files->packages(),now);
    }
    using C=Ap01SetCommitResult;if(result==C::Unknown)unknown(command.transaction);
    if(result==C::Pending||result==C::Cancelled)syncProgress();
    else if(result==C::RebootFailed||result==C::DrainTimeout||result==C::Package)
        publish(UI::Failed,8,result==C::RebootFailed?"reboot_failed":result==C::DrainTimeout?"write_drain_timeout":"package_rejected");
    return reply(result==C::Pending?202:result==C::Cancelled?200:result==C::Unknown?503:409,
        result==C::Pending||result==C::Cancelled?"":result==C::Unknown?"operation_unknown":result==C::Busy?"write_drain_pending":result==C::DrainTimeout?"write_drain_timeout":result==C::RebootFailed?"reboot_failed":"transaction_rejected");
}
