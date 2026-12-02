#include "app_set_journal.h"
#include "app_set_selection.h"
#include "app_reboot.h"
#include "app_set_download.h"
#include "app_set_commit.h"
#include "app_set_begin.h"
#include "app_set_cleanup.h"
#include "app_set_http.h"
#include "app_set_service.h"
#include "native_maintenance.h"
#include "native_json.h"
#include "native_integrity.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <fstream>
#include <iterator>
#include <iostream>
using P=Ap01SetPhase;using R=Ap01SetJournalResult;
static unsigned checks;
#define CHECK(x) do {++checks;if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);abort();}}while(0)
static const uint8_t mac[6]={1,2,3,4,5,6};
static const char *paths[]={"/resource/app-store/journal.0","/resource/app-store/journal.1"};
struct Disk {
    std::map<std::string,std::vector<uint8_t>> files;
    std::string opened;
    int cut=320,journalCut=-1;bool lost=false,failOpen=false,failClose=false,failRead=false,failSize=false,failExists=false;
    bool removeLost=false,removeFails=false,checkCleanupBarrier=false;unsigned removes=0;
    uint64_t freeBytes=1u<<26;bool mkdirFails=false;
    bool renameLost=false,renameFails=false;unsigned renames=0;
    unsigned lostWriteAt=0;
    unsigned writes=0,handles=0,opens=0;size_t position=0;bool append=false;
    Ap01VfsOps ops(){Ap01VfsOps v{};v.context=this;
        v.exists=[](void *p,const char *s){auto &d=*(Disk*)p;return d.failExists?-1:int(d.files.count(s));};
        v.open=[](void *p,const char *s,unsigned flags){auto &d=*(Disk*)p;if(d.failOpen)return -1;
            CHECK(!d.handles);if(!flags&&!d.files.count(s))return -1;d.opened=s;++d.handles;++d.opens;
            if(flags==1)d.files[s].clear();d.append=flags==2;d.position=0;return 1;};
        v.close=[](void *p,int){auto &d=*(Disk*)p;CHECK(d.handles==1);--d.handles;return d.failClose?-1:0;};
        v.size=[](void *p,int)->int32_t{auto &d=*(Disk*)p;return d.failSize?-1:int32_t(d.files[d.opened].size());};
        v.read=[](void *p,int,void *b,size_t n){auto &d=*(Disk*)p;if(d.failRead)return -1;
            n=std::min(n,d.files[d.opened].size()-d.position);memcpy(b,d.files[d.opened].data()+d.position,n);d.position+=n;return int(n);};
        v.write=[](void *p,int,const void *b,size_t n){auto &d=*(Disk*)p;++d.writes;
            int cap=d.journalCut>=0&&d.opened.find("/journal.")!=std::string::npos?d.journalCut:d.cut;
            size_t keep=std::min(n,size_t(cap));auto src=(const uint8_t*)b;
            if(d.append)d.files[d.opened].insert(d.files[d.opened].end(),src,src+keep);
            else d.files[d.opened].assign(src,src+keep);return d.lost||(d.lostWriteAt&&d.writes==d.lostWriteAt)?-1:int(keep);};
        v.remove=[](void *p,const char *path){auto &d=*(Disk*)p;++d.removes;
            if(d.checkCleanupBarrier)for(auto journal:paths){Ap01SetRecord r;CHECK(d.files[journal].size()==320);
                CHECK(ap01DecodeSetRecord(d.files[journal].data(),r));
                CHECK(r.phase==P::Succeeded||r.phase==P::FailedRolledBack||r.phase==P::Cancelled||r.phase==P::RecoveryRequired);}
            if(d.removeFails)return -1;d.files.erase(path);return d.removeLost?-1:0;};
        v.mkdir=[](void *p,const char *path){auto &d=*(Disk*)p;if(d.mkdirFails)return -1;d.files[path]={};return 0;};
        v.statfs=[](void *p,const char *,uint64_t *total,uint64_t *used){*total=1u<<26;*used=*total-((Disk*)p)->freeBytes;return 0;};
        v.rename=[](void *p,const char *from,const char *to){auto &d=*(Disk*)p;++d.renames;
            if(d.renameFails||!d.files.count(from)||d.files.count(to))return -1;
            d.files[to]=d.files[from];d.files.erase(from);return d.renameLost?-1:0;};
        v.seek=[](void *p,int,int32_t offset,unsigned whence)->int32_t{auto &d=*(Disk*)p;
            if(whence||offset<0||size_t(offset)>d.files[d.opened].size())return -1;d.position=unsigned(offset);return offset;};return v;}
};
static Ap01SetRecord initial(){Ap01SetRecord r{};r.sequence=1;r.newVersion=1;r.newDigest[0]=7;
    r.transaction[0]=1;r.requestDigest[0]=2;r.changedMask=3;r.changedBytes=512;
    memcpy(r.mac,mac,6);strcpy(r.principal,"owner");return r;}
static void install(Disk &d,unsigned slot,const Ap01SetRecord &r){uint8_t bytes[320];CHECK(ap01EncodeSetRecord(r,bytes));d.files[paths[slot]]={bytes,bytes+320};}
static void crc(std::vector<uint8_t> &b){auto n=ap01_native_crc32(b.data(),316);for(unsigned i=0;i<4;++i)b[316+i]=uint8_t(n>>(8*i));}
static void codec(){auto r=initial();uint8_t b[320];Ap01SetRecord decoded;
    CHECK(ap01EncodeSetRecord(r,b));CHECK(ap01DecodeSetRecord(b,decoded));CHECK(decoded.changedMask==3&&decoded.newVersion==1);
    for(unsigned i=0;i<320;++i){auto c=std::vector<uint8_t>(b,b+320);c[i]^=1;CHECK(!ap01DecodeSetRecord(c.data(),decoded));}
    for(unsigned i: {61u,62u,63u,76u,79u,102u,103u,265u,315u}){
        auto c=std::vector<uint8_t>(b,b+320);c[i]=1;crc(c);CHECK(!ap01DecodeSetRecord(c.data(),decoded));}
    auto bad=r;bad.readyMask=4;CHECK(!ap01EncodeSetRecord(bad,b));
    bad=r;bad.principal[6]='x';CHECK(!ap01EncodeSetRecord(bad,b));
    bad=r;bad.trialBoot=1;CHECK(!ap01EncodeSetRecord(bad,b));
    bad=r;bad.changedBytes=511;CHECK(!ap01EncodeSetRecord(bad,b));
    bad=r;bad.changedMask=0;bad.changedBytes=0;CHECK(ap01EncodeSetRecord(bad,b));
}
static void torn(){
    for(unsigned target=0;target<2;++target)for(int cut=0;cut<320;++cut){Disk d;auto a=initial();a.sequence=2-target;
        install(d,target^1,a);Ap01SetJournal j(d.ops(),mac);CHECK(j.load()==R::Ok);
        auto b=a;b.readyMask=1;d.cut=cut;CHECK(j.save(b)==R::Unknown);CHECK(!j.writable());
        unsigned writes=d.writes;CHECK(j.save(b)==R::Unknown&&d.writes==writes);
        CHECK(j.load()==R::Ok);CHECK(j.current()->sequence==a.sequence&&j.current()->readyMask==0);CHECK(!d.handles);
    }
    for(int fault=0;fault<6;++fault){Disk d;auto a=initial();install(d,0,a);Ap01SetJournal j(d.ops(),mac);CHECK(j.load()==R::Ok);
        auto b=a;b.readyMask=1;
        if(fault==0)d.lost=true;if(fault==1)d.failClose=true;if(fault==2)d.failOpen=true;
        if(fault==3)d.failRead=true;if(fault==4)d.failSize=true;if(fault==5)d.failExists=true;
        CHECK(j.save(b)==R::Unknown);CHECK(!j.writable());CHECK(!j.current());CHECK(!d.handles);
        d.lost=d.failClose=d.failOpen=d.failRead=d.failSize=d.failExists=false;
        CHECK(j.load()==R::Ok);CHECK(j.current()->sequence==uint64_t(fault==2?1:2));
    }
}
static void recovery(){
    Disk d;Ap01SetJournal j(d.ops(),mac);CHECK(j.save(initial())==R::Unknown);CHECK(j.load()==R::Empty);
    auto r=initial();CHECK(j.save(r)==R::Ok);r.readyMask=3;r.phase=P::Ready;CHECK(j.save(r)==R::Ok);
    r.phase=P::SwitchPending;CHECK(j.save(r)==R::Ok);r.phase=P::TrialStarted;r.trialStarts=1;r.trialBoot=11;CHECK(j.save(r)==R::Ok);
    auto bad=r;bad.trialBoot=12;CHECK(j.save(bad)==R::Invalid);
    r.phase=P::Succeeded;r.cleanupPending=1;CHECK(j.save(r)==R::Ok);
    auto next=initial();next.transaction[0]=2;next.oldVersion=1;next.newVersion=2;next.oldDigest[0]=7;next.newDigest[0]=8;
    CHECK(j.save(next)==R::Invalid);r.cleanupPending=0;CHECK(j.save(r)==R::Ok);
    bad=next;bad.oldDigest[0]=6;CHECK(j.save(bad)==R::Invalid);CHECK(j.save(next)==R::Ok);CHECK(j.load()==R::Ok);
    next.readyMask=3;next.phase=P::Ready;CHECK(j.save(next)==R::Ok);next.phase=P::SwitchPending;CHECK(j.save(next)==R::Ok);
    next.phase=P::TrialStarted;next.trialStarts=1;next.trialBoot=21;CHECK(j.save(next)==R::Ok);
    next.phase=P::RollbackPending;next.error=7;CHECK(j.save(next)==R::Ok);
    next.phase=P::RollbackStarted;next.rollbackStarts=1;next.rollbackBoot=21;CHECK(j.save(next)==R::Invalid);
    next.rollbackBoot=22;CHECK(j.save(next)==R::Ok);CHECK(j.load()==R::Ok);
    next.phase=P::FailedRolledBack;CHECK(j.save(next)==R::Ok);
    auto retry=initial();retry.transaction[0]=3;retry.oldVersion=1;retry.newVersion=3;retry.oldDigest[0]=7;retry.newDigest[0]=9;
    CHECK(j.save(retry)==R::Ok);CHECK(j.load()==R::Ok);
    // Empty initial set can be rolled back without ever invoking an App.
    Disk empty;Ap01SetJournal e(empty.ops(),mac);CHECK(e.load()==R::Empty);r=initial();CHECK(e.save(r)==R::Ok);
    r.phase=P::Ready;r.readyMask=3;CHECK(e.save(r)==R::Ok);r.phase=P::SwitchPending;CHECK(e.save(r)==R::Ok);
    r.phase=P::RollbackPending;r.error=1;CHECK(e.save(r)==R::Ok);r.phase=P::RollbackStarted;r.rollbackStarts=1;r.rollbackBoot=2;CHECK(e.save(r)==R::Ok);
    r.phase=P::RecoveryRequired;CHECK(e.save(r)==R::Ok);
    Ap01AppWriteGate gate;Ap01AppReboot reboot;
    Ap01SetService service(empty.ops(),e,gate,reboot,{},mac,3,0);
    uint8_t seq[8]={1};Ap01HttpRequest request{};
    request.method="POST";request.path="/api/app/update/retry-rollback";request.deviceMac="010203040506";
    request.requestId="01000000000000000000000000000000";request.contentType="application/octet-stream";
    request.body=seq;request.length=sizeof(seq);
    CHECK(service.handle(request,r.principal,0).status==409);
    seq[0]=uint8_t(e.current()->sequence);
    CHECK(service.handle(request,"stranger",0).status==404);
    CHECK(service.handle(request,r.principal,0).status==202&&e.load()==R::Ok);
    auto accepted=e.current()->sequence;
    CHECK(service.handle(request,r.principal,0).status==202&&e.current()->sequence==accepted);
    CHECK(e.current()->phase==P::RollbackPending&&!e.current()->rollbackBoot&&e.current()->error==1);
    r=*e.current();r.phase=P::RollbackStarted;r.rollbackStarts=1;r.rollbackBoot=4;CHECK(e.save(r)==R::Ok);
    r.phase=P::FailedRolledBack;CHECK(e.save(r)==R::Ok);retry=initial();retry.transaction[0]=2;CHECK(e.save(retry)==R::Ok);
}
static void corrupt(){
    Disk retired;
    retired.files["/resource/app-store/update.0"]={1,2,3};
    retired.files["/resource/app-store/update.1"]={4,5,6};
    Ap01SetJournal fresh(retired.ops(),mac);
    CHECK(fresh.load()==R::Empty&&fresh.save(initial())==R::Ok);
    CHECK(retired.files["/resource/app-store/update.0"]==std::vector<uint8_t>({1,2,3}));
    CHECK(retired.files["/resource/app-store/update.1"]==std::vector<uint8_t>({4,5,6}));
    auto a=initial();
    for(int kind=0;kind<8;++kind){Disk d;install(d,0,a);auto b=a;
        if(kind==0)b.requestDigest[0]++;if(kind==1)b.sequence=3;
        if(kind==2){b.sequence=2;b.phase=P::TrialStarted;b.readyMask=3;b.trialStarts=1;b.trialBoot=1;}
        if(kind==3)b.mac[0]++;
        install(d,1,b);
        if(kind==4)d.files[paths[1]][0]^=1;
        if(kind==5)d.files[paths[1]][4]=3;
        if(kind==6){d.files[paths[0]].resize(2);d.files[paths[1]].resize(3);}
        Ap01SetJournal j(d.ops(),mac);auto result=j.load();
        CHECK(result==(kind==4||kind==5||kind==7?R::Ok:R::Corrupt));
        CHECK(j.writable()==(kind==4||kind==5||kind==7));
    }
    for(int fault=0;fault<5;++fault){Disk d;install(d,0,a);
        d.failExists=fault==0;d.failOpen=fault==1;d.failClose=fault==2;d.failRead=fault==3;d.failSize=fault==4;
        Ap01SetJournal j(d.ops(),mac);CHECK(j.load()==R::Io);CHECK(!j.writable());CHECK(!d.handles);
    }
}
struct Preflight {
    bool candidate=true,old=true;unsigned calls=0;
    static bool check(void *p,const uint8_t *digest,uint64_t version){auto &s=*(Preflight*)p;++s.calls;
        CHECK(version!=0);return digest[0]==7?s.candidate:s.old;}
};
static void selection(){
    using M=Ap01SetBootMode;
    for(int scenario=0;scenario<7;++scenario){Disk d;auto r=initial();r.oldVersion=1;r.oldDigest[0]=6;r.newVersion=2;
        r.phase=P::SwitchPending;r.readyMask=3;install(d,0,r);Ap01SetJournal j(d.ops(),mac);CHECK(j.load()==R::Ok);
        Preflight check;check.candidate=scenario!=3;check.old=scenario!=4;
        Ap01SetSelector boot(j,10);
        if(scenario==5)d.lost=true;
        auto chosen=boot.select(&check,Preflight::check);
        if(scenario==5){CHECK(chosen.mode==M::Maintenance);CHECK(!j.current());d.lost=false;CHECK(j.load()==R::Ok);
            CHECK(j.current()->phase==P::TrialStarted);}
        else if(scenario==3){CHECK(chosen.mode==M::Maintenance&&j.current()->phase==P::RecoveryRequired);continue;}
        else CHECK(chosen.mode==M::Trial&&chosen.version==2);
        CHECK(boot.select(&check,Preflight::check).mode==M::Maintenance);
        if(scenario==0){CHECK(boot.accept());CHECK(j.current()->phase==P::Succeeded);CHECK(boot.accept());
            Ap01SetSelector next(j,11);CHECK(next.select(&check,Preflight::check).mode==M::Stable);continue;}
        if(scenario==1||scenario==6){boot.failed(99);CHECK(j.current()->phase==P::RecoveryRequired);}
        CHECK(j.load()==R::Ok);Ap01SetSelector next(j,11);
        CHECK(next.select(&check,Preflight::check).mode==M::Maintenance);
        CHECK(j.current()->phase==P::RecoveryRequired&&!j.current()->rollbackStarts);
    }
    Disk d;Ap01SetJournal j(d.ops(),mac);CHECK(j.load()==R::Empty);Preflight check;
    Ap01SetSelector empty(j,1);CHECK(empty.select(&check,Preflight::check).mode==M::Maintenance);CHECK(!check.calls);
}
static void observation(){
    using D=Ap01SetHealthDecision;
    // Stable restart waits for real health, never writes a new acceptance record.
    for(bool fault: {false,true}){
        Disk disk;auto r=initial();r.phase=P::Succeeded;r.readyMask=3;r.trialStarts=1;r.trialBoot=98;
        install(disk,0,r);Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Ok);
        Ap01SetSelector select(journal,99);Preflight check;
        CHECK(select.select(&check,Preflight::check).mode==Ap01SetBootMode::Stable);
        select.beginObservation(100);
        CHECK(select.observe(100,false,false)==D::Waiting);
        CHECK(select.observe(101,true,fault)==(fault?D::Maintenance:D::Approved));
        CHECK(journal.current()->sequence==r.sequence&&journal.current()->phase==P::Succeeded);
    }
    for(unsigned scenario=0;scenario<7;++scenario){Disk disk;auto r=initial();r.phase=P::SwitchPending;r.readyMask=3;
        install(disk,0,r);Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Ok);
        Ap01SetSelector select(journal,1);Preflight check;CHECK(select.select(&check,Preflight::check).mode==Ap01SetBootMode::Trial);
        uint32_t base=scenario==1?UINT32_MAX-1000:0;select.beginObservation(base);select.beginObservation(base+50000);
        if(scenario==4)disk.lost=true;
        CHECK(select.observe(base,false,false)==D::Waiting);
        D last=select.observe(base+(scenario==2?30000:16000),scenario!=2,scenario==6);
        CHECK(last==((scenario==2||scenario==4||scenario==6)?D::Maintenance:D::Approved));
        if(last==D::Approved)CHECK(journal.current()->phase==P::Succeeded);
        if(scenario==4)CHECK(!journal.current());
        CHECK(select.observe(base+90000,true,false)==last);
    }
    Disk disk;auto rollback=initial();rollback.phase=P::RollbackPending;rollback.readyMask=3;rollback.error=1;
    rollback.trialStarts=1;rollback.trialBoot=98;
    install(disk,0,rollback);Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Ok);
    Ap01SetSelector select(journal,99);Preflight check;
    CHECK(select.select(&check,Preflight::check).mode==Ap01SetBootMode::Rollback);
    select.beginObservation(100);
    CHECK(select.observe(30100,true,false)==D::Maintenance);
    CHECK(journal.current()->phase==P::RecoveryRequired);
}
static void rebootScheduling(){
    using S=Ap01RebootState;
    for(uint32_t base: {0u,UINT32_MAX-100u}){Ap01AppReboot reboot;unsigned calls=0;
        auto callback=[](void *p){++*(unsigned*)p;};
        CHECK(reboot.state(base)==S::Idle);reboot.request(base);reboot.request(base+1000);
        CHECK(reboot.state(base-1)==S::Pending);
        reboot.tick(base-1,&calls,callback);CHECK(!calls);
        reboot.tick(base+249,&calls,callback);CHECK(!calls);
        reboot.tick(base+250,&calls,callback);CHECK(calls==1&&reboot.state(base+250)==S::Invoked);
        reboot.tick(base+1000,&calls,callback);CHECK(calls==1);
        CHECK(reboot.state(base+5001)==S::Failed);reboot.request(base+6000);CHECK(reboot.state(base+6000)==S::Failed);
        CHECK(reboot.state(base)==S::Failed);
    }
    Ap01AppReboot noCallback;noCallback.request(0);noCallback.tick(250,nullptr,nullptr);
    CHECK(noCallback.state(250)==S::Failed);
    Ap01AppReboot stalled;stalled.request(0);CHECK(stalled.state(5001)==S::Failed);
}
static void downloads(){
    using D=Ap01SetDownloadResult;
    for(int cut=0;cut<832;++cut){Disk disk;auto r=initial();r.changedBytes=1024;
        install(disk,0,r);Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Ok);
        Ap01Manifest manifest{};manifest.sequence=1;manifest.count=2;memcpy(manifest.digest,r.newDigest,32);
        manifest.entries[0].package_bytes=manifest.entries[1].package_bytes=512;
        Ap01SetDownload download(disk.ops(),journal,manifest);uint8_t bytes[512];memset(bytes,0x57,sizeof(bytes));
        disk.cut=cut<512?cut:512;disk.journalCut=cut<512?-1:cut-512;CHECK(download.chunk(r.transaction,0,0,bytes,512)==D::Unknown);
        CHECK(download.chunk(r.transaction,1,0,bytes,512)==D::Unknown);
        disk.cut=1024;disk.journalCut=-1;CHECK(journal.load()==R::Ok);CHECK(journal.current()->received[0]==0);
        Ap01SetDownload resumed(disk.ops(),journal,manifest);
        CHECK(resumed.chunk(r.transaction,0,0,bytes,512)==D::Ok);
        CHECK(journal.current()->received[0]==512&&journal.current()->received[1]==0);
        CHECK(resumed.chunk(r.transaction,0,0,bytes,512)==D::Ok);
        bytes[0]^=1;CHECK(resumed.chunk(r.transaction,0,0,bytes,512)==D::Conflict);
        CHECK(resumed.chunk(r.transaction,1,0,bytes,512)==D::Ok);
        CHECK(journal.current()->received[1]==512);CHECK(journal.load()==R::Ok);
        CHECK(journal.current()->received[0]==512&&journal.current()->received[1]==512);
        CHECK(resumed.chunk(r.transaction,1,512,bytes,1)==D::Bounds);
        auto wrong=r;wrong.transaction[0]++;CHECK(resumed.chunk(wrong.transaction,1,0,bytes,1)==D::Conflict);
    }
}
static void publication(const char *package){
    using D=Ap01SetDownloadResult;
    std::ifstream input(package,std::ios::binary);CHECK(bool(input));
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)),{});
    AppPackageReader reader{&bytes,uint32_t(bytes.size()),[](void *p,uint32_t at,uint8_t *out,uint32_t n){auto &b=*(std::vector<uint8_t>*)p;
        if(at>b.size()||n>b.size()-at)return false;memcpy(out,b.data()+at,n);return true;}};
    AppPackageView view{};AppPackageLimits limits{1u<<24,1u<<25,1u<<24,1u<<24,127,nullptr,3};CHECK(appPackageValidate(reader,limits,view)==AppPackageError::Ok);
    Ap01Manifest manifest{};manifest.sequence=1;manifest.count=1;manifest.digest[0]=7;
    auto &e=manifest.entries[0];strcpy(e.id,view.app_id);strcpy(e.version,view.version);memcpy(e.digest,view.digest,32);
    e.package_bytes=bytes.size();e.image_bytes=view.image_bytes+view.bss_bytes;e.heap_bytes=view.heap_bytes;e.stack_bytes=view.stack_bytes;
    e.capabilities=view.required_services;
    const char *hex="0123456789abcdef";std::string final="/resource/app-store/packages/";
    for(auto b:e.digest){final+=hex[b>>4];final+=hex[b&15];}final+=".apx";
    for(unsigned scenario=0;scenario<8;++scenario){
        using C=Ap01SetCommitResult;
        Disk disk;auto r=initial();r.changedMask=r.readyMask=1;r.changedBytes=bytes.size();r.received[0]=bytes.size();
        if(scenario==6)r.readyMask=0;
        install(disk,0,r);Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Ok);
        Ap01AppWriteGate gate;CHECK(gate.writes(true));Ap01AppReboot reboot;Ap01SetCommit commit(journal,gate,reboot);
        struct Packages {AppPackageReader reader;bool fail;unsigned opens=0,closes=0;} state{reader,scenario==5};
        Ap01ManifestPackages packages{&state,[](void *p,const Ap01ManifestEntry &,AppPackageReader &out){
            auto &s=*(Packages*)p;if(s.fail)return false;++s.opens;out=s.reader;return true;
        },[](void *p,AppPackageReader &out){++((Packages*)p)->closes;out={};}};
        if(scenario==1||scenario==2)CHECK(gate.enter());
        if(scenario==3)disk.journalCut=20;
        if(scenario==4)disk.lostWriteAt=2;
        uint8_t expected[32]{};if(scenario==7)expected[0]=1;
        auto call=[&](uint32_t now){return commit.commit(r.transaction,expected,0,manifest,packages,now);};
        auto result=call(0);CHECK(state.opens==state.closes);
        if(scenario>=5){CHECK(result==(scenario==5?C::Package:scenario==6?C::NotReady:C::Conflict));
            CHECK(gate.writable()&&reboot.state(0)==Ap01RebootState::Idle);continue;}
        CHECK(!gate.writable()&&gate.held()&&!gate.writes(true));
        if(scenario==1||scenario==2){CHECK(result==C::Busy&&journal.current()->phase==P::Receiving);
            CHECK(reboot.state(0)==Ap01RebootState::Idle);gate.leave();
            result=call(scenario==2?5000:100);
            if(scenario==2){CHECK(result==C::DrainTimeout&&reboot.state(5000)==Ap01RebootState::Idle);continue;}}
        if(scenario==3||scenario==4){CHECK(result==C::Unknown);CHECK(reboot.state(0)==Ap01RebootState::Idle);
            disk.journalCut=-1;disk.lostWriteAt=0;CHECK(journal.load()==R::Ok);
            Ap01SetCommit restored(journal,gate,reboot);
            CHECK(restored.commit(r.transaction,expected,0,manifest,packages,100)==C::Pending);
        }else CHECK(result==C::Pending);
        CHECK(journal.current()->phase==P::SwitchPending);auto sequence=journal.current()->sequence;
        CHECK(call(200)==C::Pending&&journal.current()->sequence==sequence);
        unsigned reboots=0;reboot.tick(500,&reboots,[](void *p){++*(unsigned*)p;});CHECK(reboots==1);
        CHECK(call(5500)==C::RebootFailed&&journal.current()->sequence==sequence);
    }
    for(unsigned fault=0;fault<7;++fault){Disk disk;disk.cut=1024;auto r=initial();r.changedMask=1;r.changedBytes=bytes.size();
        install(disk,0,r);Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Ok);
        Ap01SetDownload download(disk.ops(),journal,manifest);
        for(uint32_t at=0;at<bytes.size();at+=1024){uint32_t n=std::min(uint32_t(bytes.size())-at,1024u);
            CHECK(download.chunk(r.transaction,0,at,bytes.data()+at,n)==D::Ok);}
        if(fault==1)disk.renameLost=true;
        if(fault==2)disk.renameFails=true;
        if(fault==3)disk.journalCut=31;
        if(fault==4)for(auto &f:disk.files)if(f.first.find(".part")!=std::string::npos)f.second.back()^=1;
        if(fault==5){disk.files[final]=bytes;disk.files[final].back()^=1;}
        if(fault==6)disk.files[final]=bytes;
        auto result=download.ready(r.transaction,0);
        CHECK(result==((fault==0||fault==6)?D::Ok:fault>=4?D::Package:D::Unknown));
        if(fault==4||fault==5){CHECK(!journal.current()->readyMask&&!disk.renames);continue;}
        disk.renameLost=disk.renameFails=false;disk.journalCut=-1;CHECK(journal.load()==R::Ok);
        Ap01SetDownload resumed(disk.ops(),journal,manifest);CHECK(resumed.ready(r.transaction,0)==D::Ok);
        CHECK(journal.current()->readyMask==1&&disk.files[final]==bytes);
        unsigned calls=disk.renames;CHECK(resumed.ready(r.transaction,0)==D::Ok&&calls==disk.renames);
        CHECK(resumed.chunk(r.transaction,0,0,bytes.data(),1)==D::State);
        CHECK(journal.load()==R::Ok&&journal.current()->readyMask==1);
    }
}
static void beginPlanning(){
    using B=Ap01SetBeginResult;
    Disk disk;Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Empty);
    Ap01Manifest manifest{};manifest.sequence=1;manifest.digest[0]=7;manifest.count=2;
    strcpy(manifest.entries[0].id,"a");strcpy(manifest.entries[1].id,"z");
    for(unsigned i=0;i<2;++i){manifest.entries[i].package_bytes=256;manifest.entries[i].digest[0]=uint8_t(i+1);}
    uint8_t transaction[16]={1};Ap01SetRecord plan{};
    constexpr uint64_t required=512+4*(64+8*160+56*40)+640;
    CHECK(ap01PlanSetBegin(journal,nullptr,manifest,transaction,mac,"owner",required+99,100,plan)==B::Space);
    CHECK(ap01PlanSetBegin(journal,nullptr,manifest,transaction,mac,"owner",required+100,100,plan)==B::New);
    CHECK(plan.changedMask==3&&plan.changedBytes==512);auto original=plan;
    CHECK(journal.save(plan)==R::Ok);plan.received[0]=128;CHECK(journal.save(plan)==R::Ok);
    auto sequence=journal.current()->sequence;
    CHECK(ap01PlanSetBegin(journal,nullptr,manifest,transaction,mac,"owner",0,100,plan)==B::Replay);
    CHECK(plan.received[0]==128&&plan.sequence==sequence&&journal.current()->sequence==sequence);
    CHECK(ap01PlanSetBegin(journal,nullptr,manifest,transaction,mac,"other",required,0,plan)==B::Conflict);
    transaction[0]=2;CHECK(ap01PlanSetBegin(journal,nullptr,manifest,transaction,mac,"owner",required,0,plan)==B::Busy);
    original.phase=P::Succeeded;original.trialStarts=1;original.trialBoot=1;original.readyMask=3;
    original.received[0]=original.received[1]=256;
    for(unsigned change=0;change<6;++change){Disk stored;auto current=original;if(change==4)current.cleanupPending=1;
        install(stored,0,current);Ap01SetJournal j(stored.ops(),mac);CHECK(j.load()==R::Ok);
        auto candidate=manifest;candidate.sequence=2;candidate.digest[0]=8;
        if(change==0)candidate.entries[0].digest[0]=9; // Only A updated, Z unchanged.
        if(change==1){candidate.count=3;candidate.entries[2]=candidate.entries[1];candidate.entries[1]=candidate.entries[0];
            strcpy(candidate.entries[1].id,"b");candidate.entries[1].digest[0]=9;} // Insertion shifts Z's index.
        if(change==2)candidate.count=1; // Removal only; no download.
        if(change==3){candidate.entries[0].digest[0]=9;candidate.entries[1].digest[0]=10;}
        auto old=manifest;if(change==5)old.digest[0]=99;
        auto result=ap01PlanSetBegin(j,&old,candidate,transaction,mac,"owner",UINT64_MAX,100,plan);
        CHECK(result==(change==4?B::Busy:change==5?B::Conflict:B::New));
        if(change<4)CHECK(plan.changedMask==(change==0?1:change==1?2:change==2?0:3));
    }
}
static void manifestPublication(const char *path){
    using M=Ap01ManifestPublishResult;
    std::ifstream input(path,std::ios::binary);CHECK(bool(input));std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)),{});
    AppPackageReader reader{&bytes,uint32_t(bytes.size()),[](void *p,uint32_t at,uint8_t *out,uint32_t n){auto &b=*(std::vector<uint8_t>*)p;
        if(at>b.size()||n>b.size()-at)return false;memcpy(out,b.data()+at,n);return true;}};
    Ap01ManifestLimits limits{8,1u<<24,1u<<24,1u<<24,1u<<24,32,256,127,1u<<28,0};
    Ap01Manifest parsed{};CHECK(ap01ReadManifest(reader,limits,parsed)==Ap01ManifestError::Ok);
    std::string stem="/resource/app-store/manifests/";const char *hex="0123456789abcdef";
    for(auto b:parsed.digest){stem+=hex[b>>4];stem+=hex[b&15];}
    for(size_t prefix=0;prefix<=bytes.size();++prefix){Disk disk;disk.files[stem+".part"]={bytes.begin(),bytes.begin()+prefix};
        CHECK(ap01PublishManifest(disk.ops(),reader,limits,parsed)==M::Ok);
        CHECK(disk.files[stem+".amf"]==bytes&&disk.renames==1);
        CHECK(ap01PublishManifest(disk.ops(),reader,limits,parsed)==M::Ok&&disk.renames==1);
    }
    for(unsigned fault=0;fault<5;++fault){Disk disk;
        if(fault==0)disk.cut=17;
        if(fault==1)disk.renameLost=true;
        if(fault==2)disk.renameFails=true;
        if(fault==3){disk.files[stem+".part"]=bytes;disk.files[stem+".part"][0]^=1;}
        if(fault==4){disk.files[stem+".amf"]=bytes;disk.files[stem+".amf"][0]^=1;}
        CHECK(ap01PublishManifest(disk.ops(),reader,limits,parsed)==(fault>=3?M::Conflict:M::Unknown));
        if(fault>=3){CHECK(!disk.writes&&!disk.renames);continue;}
        disk.cut=320;disk.renameLost=disk.renameFails=false;
        CHECK(ap01PublishManifest(disk.ops(),reader,limits,parsed)==M::Ok);
        CHECK(disk.files[stem+".amf"]==bytes);
    }
    for(unsigned fault=0;fault<6;++fault){Disk disk;Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Empty);
        uint8_t transaction[16]={9};Ap01SetRecord plan{};
        if(fault==1)disk.freeBytes=1;
        if(fault==2)disk.renameLost=true;
        if(fault==3)disk.journalCut=31;
        if(fault==4)disk.mkdirFails=true;
        auto result=ap01BeginSet(journal,disk.ops(),nullptr,reader,limits,transaction,mac,"owner",4096,parsed,plan);
        using B=Ap01SetBeginResult;
        CHECK(result==(fault==1?B::Space:fault>=2&&fault<=4?B::Unknown:B::New));
        if(fault==1){CHECK(!disk.writes&&!disk.renames);continue;}
        if(fault==3){CHECK(journal.load()==R::Corrupt);CHECK(disk.files[stem+".amf"]==bytes);continue;}
        if(fault==2||fault==4){CHECK(!journal.current());CHECK(journal.load()==R::Empty);
            disk.renameLost=disk.mkdirFails=false;
            CHECK(ap01BeginSet(journal,disk.ops(),nullptr,reader,limits,transaction,mac,"owner",4096,parsed,plan)==B::New);}
        CHECK(journal.current()->phase==P::Receiving&&disk.files[stem+".amf"]==bytes);
        unsigned writes=disk.writes;disk.freeBytes=0;
        CHECK(ap01BeginSet(journal,disk.ops(),nullptr,reader,limits,transaction,mac,"owner",4096,parsed,plan)==B::Replay);
        CHECK(disk.writes==writes);
    }
    auto corrupted=bytes;corrupted.back()^=1;reader.context=&corrupted;Disk disk;
    CHECK(ap01PublishManifest(disk.ops(),reader,limits,parsed)==M::Invalid&&!disk.opens&&!disk.writes);
}
static void cancellation(){
    using C=Ap01SetCommitResult;using S=Ap01RebootState;
    for(unsigned scenario=0;scenario<8;++scenario){Disk disk;auto r=initial();
        r.phase=scenario==0?P::Receiving:scenario==1?P::Ready:scenario==3?P::TrialStarted:scenario==4?P::Succeeded:P::SwitchPending;
        if(scenario)r.readyMask=3;
        if(scenario==3||scenario==4){r.trialStarts=1;r.trialBoot=11;}
        install(disk,0,r);Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Ok);
        Ap01AppWriteGate gate;CHECK(gate.writes(true));Ap01AppReboot reboot;
        Ap01SetCommit action(journal,gate,reboot);
        if(r.phase==P::SwitchPending)reboot.request(0);
        unsigned calls=0;if(scenario==5)reboot.tick(250,&calls,[](void *p){++*(unsigned*)p;});
        if(scenario==6)disk.lost=true;if(scenario==7)disk.cut=17;
        if(scenario==3){CHECK(gate.enter());CHECK(action.cancel(r.transaction,0)==C::Busy);gate.leave();}
        auto result=action.cancel(r.transaction,100);
        CHECK(result==(scenario==3?C::Pending:scenario==4?C::State:scenario==5?C::RebootInFlight:scenario>=6?C::Unknown:C::Cancelled));
        if(scenario==5){CHECK(calls==1&&journal.current()->phase==P::SwitchPending);continue;}
        if(scenario==4){CHECK(journal.current()->phase==P::Succeeded);continue;}
        if(scenario==3){CHECK(journal.current()->phase==P::RollbackPending&&gate.drained());
            auto seq=journal.current()->sequence;CHECK(action.cancel(r.transaction,200)==C::Pending&&journal.current()->sequence==seq);
            reboot.tick(400,&calls,[](void *p){++*(unsigned*)p;});CHECK(calls==1);
            CHECK(action.cancel(r.transaction,6000)==C::RebootFailed);continue;}
        CHECK(reboot.state(100)==S::Idle);reboot.tick(1000,&calls,[](void *p){++*(unsigned*)p;});CHECK(!calls);
        if(scenario>=6){disk.lost=false;disk.cut=320;CHECK(journal.load()==R::Ok);
            CHECK(journal.current()->phase==(scenario==6?P::Cancelled:P::SwitchPending));}
        else {CHECK(journal.current()->phase==P::Cancelled&&journal.current()->cleanupPending);
            auto seq=journal.current()->sequence;CHECK(action.cancel(r.transaction,200)==C::Cancelled&&journal.current()->sequence==seq);}
    }
}
static void cleanup(){
    using C=Ap01SetCleanupResult;
    Ap01Manifest old{},candidate{};old.sequence=1;old.digest[0]=1;old.count=2;
    candidate=old;candidate.sequence=2;candidate.digest[0]=2;
    old.entries[0].digest[0]=3;candidate.entries[0].digest[0]=4;
    old.entries[1].digest[0]=candidate.entries[1].digest[0]=5;
    auto packagePath=[](unsigned byte){std::string path="/resource/app-store/packages/";const char *hex="0123456789abcdef";
        path+=hex[byte>>4];path+=hex[byte&15];path+=std::string(62,'0');return path+".apx";};
    for(unsigned phase=0;phase<3;++phase)for(unsigned fault=0;fault<5;++fault){Disk disk;auto record=initial();
        record.sequence=2;record.oldVersion=1;record.oldDigest[0]=1;record.newVersion=2;record.newDigest[0]=2;
        record.readyMask=3;record.phase=phase==0?P::Succeeded:phase==1?P::FailedRolledBack:P::Cancelled;
        record.cleanupPending=1;
        if(phase<2){record.trialStarts=1;record.trialBoot=1;}
        if(phase==1){record.rollbackStarts=1;record.rollbackBoot=2;record.error=1;}
        auto prior=record;prior.sequence=1;prior.cleanupPending=0;
        prior.phase=phase==0?P::TrialStarted:phase==1?P::RollbackStarted:P::SwitchPending;
        install(disk,0,record);install(disk,1,prior);
        for(unsigned digest=3;digest<=5;++digest){
            disk.files[packagePath(digest)]={uint8_t(digest)};
        }
        std::string incoming="/resource/app-store/incoming/01"+std::string(30,'0')+"-0.part";
        disk.files[incoming]={1};
        disk.checkCleanupBarrier=true;
        Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Ok);
        if(fault==1)disk.cut=10;if(fault==2)disk.removeFails=true;if(fault==3)disk.removeLost=true;if(fault==4)disk.lostWriteAt=2;
        CHECK(ap01CleanupSet(journal,disk.ops(),&old,candidate)==(fault?C::Unknown:C::Ok));
        if(fault==1)CHECK(!disk.removes);
        CHECK(disk.files.count(packagePath(5))&&disk.files.count(packagePath(phase==0?4:3)));
        disk.cut=320;disk.removeFails=disk.removeLost=false;disk.lostWriteAt=0;
        CHECK(journal.load()==R::Ok);CHECK(ap01CleanupSet(journal,disk.ops(),&old,candidate)==C::Ok);
        CHECK(!journal.current()->cleanupPending&&!disk.files.count(packagePath(phase==0?3:4))&&!disk.files.count(incoming));
        unsigned removes=disk.removes;CHECK(ap01CleanupSet(journal,disk.ops(),&old,candidate)==C::Ok&&disk.removes==removes);
    }
}
static std::vector<uint8_t> loadBytes(const char *path){std::ifstream f(path,std::ios::binary);CHECK(bool(f));return {(std::istreambuf_iterator<char>(f)),{}};}
static AppPackageReader bytesReader(std::vector<uint8_t> &bytes){return {&bytes,uint32_t(bytes.size()),[](void *p,uint32_t at,uint8_t *out,uint32_t n){
    auto &b=*(std::vector<uint8_t>*)p;if(at>b.size()||n>b.size()-at)return false;memcpy(out,b.data()+at,n);return true;}};}
static std::string digestPath(const char *prefix,const uint8_t *digest,const char *suffix){std::string path=prefix;const char *hex="0123456789abcdef";
    for(unsigned i=0;i<32;++i){path+=hex[digest[i]>>4];path+=hex[digest[i]&15];}return path+suffix;}
static void fullTransactions(const char *appPath,const char *manifestPath,const char *peerPath){
    using B=Ap01SetBeginResult;using D=Ap01SetDownloadResult;using C=Ap01SetCommitResult;using M=Ap01SetBootMode;
    auto original=loadBytes(manifestPath);std::vector<uint8_t> originals[2]={loadBytes(appPath),loadBytes(peerPath)};
    Ap01ManifestLimits limits{8,1u<<24,1u<<24,1u<<24,1u<<24,32,256,127,1u<<28,0};
    // Fresh install, then single or batch update, with success or whole-set rollback.
    for(unsigned scenario=0;scenario<4;++scenario){Disk disk;disk.cut=1024;
        Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Empty);
        auto currentBytes=original;Ap01Manifest current{};
        struct Store {Disk &disk;Ap01ManifestLimits limits;
            static bool open(void *p,const Ap01ManifestEntry &e,AppPackageReader &out){auto &s=*(Store*)p;
                auto it=s.disk.files.find(digestPath("/resource/app-store/packages/",e.digest,".apx"));if(it==s.disk.files.end())return false;
                out=bytesReader(it->second);return true;}
            static void close(void *,AppPackageReader &r){r={};}
            static bool check(void *p,const uint8_t *digest,uint64_t version){auto &s=*(Store*)p;
                auto it=s.disk.files.find(digestPath("/resource/app-store/manifests/",digest,".amf"));if(it==s.disk.files.end())return false;
                Ap01Manifest parsed{};return ap01ReadManifest(bytesReader(it->second),s.limits,parsed)==Ap01ManifestError::Ok&&
                    parsed.sequence==version&&!memcmp(parsed.digest,digest,32)&&
                    ap01CheckManifestPackages(parsed,{p,open,close})==Ap01ManifestError::Ok;}
        } store{disk,limits};Ap01ManifestPackages packages{&store,Store::open,Store::close};
        for(unsigned generation=0;generation<2;++generation){
            auto nextBytes=original;std::vector<uint8_t> payloads[2]={originals[0],originals[1]};
            if(generation){
                for(unsigned i=0;i<2;++i)if(i==0||(scenario&1)){
                    auto &b=payloads[i];memset(b.data()+160,0,32);memcpy(b.data()+160,"d3-test",7);
                    memset(b.data()+192,0,32);uint8_t digest[32];syncSha256(b.data(),b.size(),digest);memcpy(b.data()+192,digest,32);
                    memcpy(nextBytes.data()+64+i*160+32,b.data()+160,32);memcpy(nextBytes.data()+64+i*160+64,digest,32);
                }
                uint64_t version=current.sequence+1;for(unsigned i=0;i<8;++i)nextBytes[16+i]=uint8_t(version>>(8*i));
                unsigned deps=nextBytes[24]|unsigned(nextBytes[25])<<8;
                for(unsigned i=0;i<deps;++i){unsigned at=64+2*160+i*40,target=nextBytes[at+2]|unsigned(nextBytes[at+3])<<8;
                    memcpy(nextBytes.data()+at+8,nextBytes.data()+64+target*160+64,32);}
                memset(nextBytes.data()+32,0,32);uint8_t digest[32];syncSha256(nextBytes.data(),nextBytes.size(),digest);memcpy(nextBytes.data()+32,digest,32);
            }
            auto nextReader=bytesReader(nextBytes),oldReader=bytesReader(currentBytes);uint8_t txn[16]={uint8_t(generation+1)};
            Ap01Manifest next{};Ap01SetRecord plan{};
            CHECK(ap01BeginSet(journal,disk.ops(),generation?&oldReader:nullptr,nextReader,limits,txn,mac,"owner",4096,next,plan)==B::New);
            CHECK(plan.changedMask==(generation&&!(scenario&1)?1:3));
            if(generation&&!(scenario&1))CHECK(!memcmp(next.entries[1].digest,current.entries[1].digest,32)&&!plan.received[1]);
            Ap01SetDownload download(disk.ops(),journal,next);Ap01AppWriteGate gate;CHECK(gate.writes(true));
            Ap01AppReboot reboot;Ap01SetCommit commit(journal,gate,reboot);
            uint8_t expected[32]{};if(generation)memcpy(expected,current.digest,32);
            for(unsigned i=0;i<2;++i)if(plan.changedMask&(1u<<i)){
                auto &b=payloads[i];for(uint32_t at=0;at<b.size();at+=1024){uint32_t n=std::min(uint32_t(b.size())-at,1024u);
                    CHECK(download.chunk(txn,i,at,b.data()+at,n)==D::Ok);}
                CHECK(download.ready(txn,i)==D::Ok);
                if(i==0&&(plan.changedMask&2))CHECK(commit.commit(txn,expected,generation?current.sequence:0,next,packages,0)==C::NotReady);
            }
            CHECK(commit.commit(txn,expected,generation?current.sequence:0,next,packages,0)==C::Pending);
            auto seq=journal.current()->sequence;CHECK(commit.commit(txn,expected,generation?current.sequence:0,next,packages,100)==C::Pending&&journal.current()->sequence==seq);
            unsigned reboots=0;reboot.tick(250,&reboots,[](void *p){++*(unsigned*)p;});CHECK(reboots==1&&gate.drained());
            CHECK(journal.load()==R::Ok);Ap01SetSelector trial(journal,10+generation*10);
            CHECK(trial.select(&store,Store::check).mode==M::Trial);
            if(generation&&scenario>=2){
                CHECK(journal.load()==R::Ok);Ap01SetSelector restarted(journal,21);
                CHECK(restarted.select(&store,Store::check).mode==M::Maintenance);
                CHECK(journal.current()->phase==P::RecoveryRequired);
            }else {trial.beginObservation(0);
                CHECK(trial.observe(0,true,false)==Ap01SetHealthDecision::Approved);
                CHECK(journal.current()->phase==P::Succeeded);}
            Ap01SetService cleaner(disk.ops(),journal,gate,reboot,limits,mac,30,4096);
            disk.checkCleanupBarrier=true;cleaner.tick(30000);
            CHECK(!journal.current()->cleanupPending&&!gate.held()&&!gate.writable());
            auto cleanupSequence=journal.current()->sequence;unsigned cleanupWrites=disk.writes;
            cleaner.tick(31000);CHECK(journal.current()->sequence==cleanupSequence&&disk.writes==cleanupWrites);
            const auto &kept=generation&&scenario>=2?current:next;
            CHECK(Store::check(&store,kept.digest,kept.sequence));
            if(generation&&!(scenario&1))CHECK(disk.files[digestPath("/resource/app-store/packages/",kept.entries[1].digest,".apx")]==originals[1]);
            if(generation){const auto &removed=scenario>=2?next:current;
                CHECK(!disk.files.count(digestPath("/resource/app-store/packages/",removed.entries[0].digest,".apx")));}
            if(!generation&&scenario==0){
                // Remove only the peer. A fresh service must reconstruct its identity
                // from disk while the candidate contains only the retained app.
                Disk copy=disk;
                Ap01SetJournal removal(copy.ops(),mac);
                CHECK(removal.load()==R::Ok);
                auto keepOne=nextBytes;
                keepOne.resize(64+160);
                keepOne[8]=224;keepOne[9]=0;keepOne[12]=1;keepOne[24]=0;
                uint64_t sequence=next.sequence+1;
                memcpy(keepOne.data()+16,&sequence,8);
                memset(keepOne.data()+32,0,32);
                uint8_t hash[32];syncSha256(keepOne.data(),keepOne.size(),hash);
                memcpy(keepOne.data()+32,hash,32);
                auto before=bytesReader(nextBytes),after=bytesReader(keepOne);
                uint8_t op[16]={42};Ap01Manifest kept{};Ap01SetRecord change{};
                CHECK(ap01BeginSet(removal,copy.ops(),&before,after,limits,op,mac,"owner",4096,kept,change)==B::New);
                CHECK(!change.changedMask);
                Ap01SetService restored(copy.ops(),removal,gate,reboot,limits,mac,31,4096);
                Ap01UpdateProgress progress;restored.updateProgress(progress);restored.tick(0);
                uint32_t seen=0;Ap01UpdateSnapshot screen;
                CHECK(progress.read(screen,seen)&&screen.kind==Ap01UpdateKind::Uninstall);
                CHECK(screen.phase==Ap01UpdatePhase::Ready&&screen.packageCount==1);
                CHECK(std::string(screen.name)==std::string(next.entries[1].id)+" "+next.entries[1].version);
            }
            if(!generation){current=next;currentBytes=nextBytes;}
        }
    }
}
static void httpService(const char *appPath,const char *manifestPath,const char *peerPath){
    auto manifest=loadBytes(manifestPath);std::vector<uint8_t> payloads[2]={loadBytes(appPath),loadBytes(peerPath)};
    Ap01ManifestLimits limits{8,1u<<24,1u<<24,1u<<24,1u<<24,32,256,127,1u<<28,0};
    for(unsigned scenario=0;scenario<4;++scenario){
        Disk disk;disk.cut=1024;Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Empty);
        Ap01AppWriteGate gate;CHECK(gate.writes(true));Ap01AppReboot reboot;
        Ap01SetService service(disk.ops(),journal,gate,reboot,limits,mac,11,4096);
        Ap01UpdateProgress progress;service.updateProgress(progress);
        Ap01UpdateSnapshot screen;uint32_t seen=0;
        struct Route {Ap01SetService &service;bool held=false,busy=false;unsigned calls=0;} route{service};
        Ap01MaintenancePort port{};port.context=&route;
        port.firmware.context=&route;port.firmware.busy=[](void *p){return ((Route *)p)->busy;};
        port.deviceCode=[](void *,char code[9]){memcpy(code,"01234567",9);return 0;};
        port.enterOperation=[](void *p){auto &r=*(Route *)p;if(r.held)return false;r.held=true;return true;};
        port.leaveOperation=[](void *p){auto &r=*(Route *)p;CHECK(r.held);r.held=false;};
        port.appUpdate=[](void *p,const Ap01HttpRequest &r,const char *principal,uint64_t now){
            auto &route=*(Route *)p;CHECK(route.held);++route.calls;return route.service.handle(r,principal,uint32_t(now));};
        LittleFSClass fs(disk.ops(),"/resource/maintenance-test");
        Ap01Maintenance maintenance(fs,port,{},"010203040506",11);CHECK(maintenance.begin());
        Ap01HttpWorkspace workspace;
        bool dropResponse=false;
        Ap01HttpRequest request{};request.token="01234567";request.deviceMac="010203040506";request.requestId="01000000000000000000000000000000";
        request.contentType="application/octet-stream";
        auto send=[&](const char *method,const char *path,uint32_t now=0,const char *owner="ap01-menu-maintenance"){
            request.method=method;request.path=path;
            if(scenario<2||strcmp(owner,"ap01-menu-maintenance"))return service.handle(request,owner,now);
            struct Wire {std::string input,output;size_t at=0;bool drop;} wire{{},{},0,dropResponse};
            wire.input=std::string(method)+" "+path+"?operation_id="+request.requestId+"&device_mac="+request.deviceMac;
            if(strstr(path,"/chunk"))wire.input+="&offset="+std::string(request.offset)+"&sha256="+request.chunkSha256;
            wire.input+=" HTTP/1.1\r\nAuthorization: Bearer "+std::string(request.token)+
                "\r\nContent-Type: application/octet-stream\r\nContent-Length: "+std::to_string(request.length)+"\r\n\r\n";
            if(request.length)wire.input.append((const char *)request.body,request.length);
            Ap01Stream stream{&wire,[](void *p,uint8_t *out,size_t n,uint64_t){auto &w=*(Wire *)p;
                n=std::min(n,std::min(size_t(17),w.input.size()-w.at));memcpy(out,w.input.data()+w.at,n);w.at+=n;return int(n);},
                [](void *p,const uint8_t *bytes,size_t n,uint64_t){auto &w=*(Wire *)p;if(w.drop)return -1;
                    n=std::min(n,size_t(19));w.output.append((const char *)bytes,n);return int(n);}};
            bool sent=ap01ServeMaintenanceHttp(maintenance,stream,now,now+5000,&workspace);
            maintenance.afterResponse(sent);CHECK(!route.held&&sent!=dropResponse);
            Ap01HttpReply reply;
            if(dropResponse){dropResponse=false;reply.status=503;return reply;}
            CHECK(sscanf(wire.output.c_str(),"HTTP/1.1 %d",&reply.status)==1);
            auto body=wire.output.find("\r\n\r\n");CHECK(body!=std::string::npos);reply.bytes=wire.output.substr(body+4).c_str();return reply;};
        std::vector<uint8_t> begin(64+manifest.size());memcpy(begin.data(),"ASB\0",4);begin[4]=1;begin[6]=64;
        for(unsigned i=0;i<4;++i)begin[48+i]=uint8_t(manifest.size()>>(8*i));
        memcpy(begin.data()+64,manifest.data(),manifest.size());
        auto beginRequest=[&](uint32_t now){request.body=begin.data();request.length=begin.size();return send("POST","/api/app/update/begin",now);};
        if(scenario>=2){
            request.token="bad";CHECK(beginRequest(0).status==401&&!journal.current()&&!route.calls);request.token="01234567";
            dropResponse=true;CHECK(beginRequest(0).status==503&&journal.current()->phase==P::Receiving);
        }
        CHECK(beginRequest(0).status==200);auto seq=journal.current()->sequence;
        CHECK(progress.read(screen,seen)&&screen.phase==Ap01UpdatePhase::Uploading&&screen.packageCount==2&&screen.packageOrdinal==1);
        CHECK(strstr(screen.name,(const char *)manifest.data()+64)&&screen.total==payloads[0].size()+payloads[1].size());
        CHECK(beginRequest(1).status==200&&journal.current()->sequence==seq);
        CHECK(!progress.read(screen,seen));
        if(scenario>=2){
            route.busy=true;request.body=nullptr;request.length=0;
            auto files=disk.files;auto writes=disk.writes,removes=disk.removes,renames=disk.renames;
            CHECK(send("GET","/api/app/status",2).status==200);
            auto receipt=send("GET","/api/app/update/result",2);
            CHECK(receipt.status==202&&strstr(receipt.bytes.c_str(),"\"phase\":\"receiving\""));
            CHECK(strstr(receipt.bytes.c_str(),"01000000000000000000000000000000"));
            CHECK(beginRequest(2).status==409);
            CHECK(send("POST","/api/app/update/commit",2).status==409);
            CHECK(send("POST","/api/app/update/cancel",2).status==409);
            CHECK(disk.files==files&&disk.writes==writes&&disk.removes==removes&&disk.renames==renames);
            CHECK(journal.current()->sequence==seq&&!route.held);
            route.busy=false;
        }
        CHECK(send("POST","/api/app/update/begin",2,"stranger").status==404);
        for(unsigned i=0;i<2;++i){
            std::string path="/api/app/package/"+std::to_string(i)+"/chunk";
            auto &b=payloads[i];
            for(uint32_t at=0;at<b.size();at+=1024){
                uint32_t n=std::min(uint32_t(b.size())-at,1024u);request.body=b.data()+at;request.length=n;
                std::string offset=std::to_string(at);request.offset=offset.c_str();uint8_t digest[32];syncSha256(request.body,n,digest);
                auto hash=digestPath("",digest,"");request.chunkSha256=hash.c_str();
                if(!i&&!at){
                    disk.lost=true;CHECK(send("PUT",path.c_str()).status==503);disk.lost=false;
                    CHECK(send("PUT",path.c_str()).status==503);
                    request.length=0;CHECK(send("GET","/api/app/update/result").status==202);request.length=n;
                }
                CHECK(send("PUT",path.c_str()).status==200);
            }
            CHECK(progress.read(screen,seen)&&screen.packageOrdinal==i+1&&screen.received==payloads[0].size()+(i?payloads[1].size():0));
            request.length=0;path="/api/app/package/"+std::to_string(i)+"/ready";
            CHECK(send("POST",path.c_str()).status==200);
        }
        request.length=0;
        if(!(scenario&1)){
            if(scenario>=2){
                dropResponse=true;CHECK(send("POST","/api/app/update/commit",100).status==503);
                CHECK(journal.current()->phase==P::SwitchPending&&reboot.state(100)==Ap01RebootState::Pending);
                seq=journal.current()->sequence;
                CHECK(send("POST","/api/app/update/commit",101).status==202&&journal.current()->sequence==seq);
            }
            CHECK(send("POST","/api/app/update/commit",102).status==202);
            CHECK(progress.read(screen,seen)&&screen.phase==Ap01UpdatePhase::Rebooting&&screen.packageCount==2);
            seq=journal.current()->sequence;CHECK(beginRequest(200).status==200);
            request.length=0;CHECK(send("POST","/api/app/update/commit",200).status==202&&journal.current()->sequence==seq);
            disk.files.erase(digestPath("/resource/app-store/manifests/",journal.current()->newDigest,".amf"));
            Ap01SetService recovered(disk.ops(),journal,gate,reboot,limits,mac,11,4096);
            request.method="POST";request.path="/api/app/update/cancel";
            CHECK(recovered.handle(request,"ap01-menu-maintenance",210).status==200);
            recovered.tick(210);CHECK(journal.current()->cleanupPending&&gate.held());
            disk.files[digestPath("/resource/app-store/manifests/",journal.current()->newDigest,".amf")]=manifest;
            disk.removeLost=true;recovered.tick(1210);CHECK(journal.current()->cleanupPending&&gate.held());
            disk.removeLost=false;unsigned writes=disk.writes;recovered.tick(2210);CHECK(disk.writes==writes);
            request.method="GET";request.path="/api/app/update/result";
            CHECK(recovered.handle(request,"ap01-menu-maintenance",2210).status==200);
            recovered.tick(2210);CHECK(!journal.current()->cleanupPending&&!gate.held()&&!gate.writable());
            CHECK(reboot.state(400)==Ap01RebootState::Idle);
            CHECK(send("GET","/api/app/update/result",400).status==200);
        }else{
            CHECK(gate.enter());CHECK(send("POST","/api/app/update/commit",100).status==409);
            CHECK(beginRequest(4000).status==200);
            begin.back()^=1;CHECK(beginRequest(4500).status==409);begin.back()^=1;
            gate.leave();request.length=0;
            auto reply=send("POST","/api/app/update/commit",5100);
            CHECK(reply.status==409&&strstr(reply.bytes.c_str(),"write_drain_timeout"));
            CHECK(journal.current()->phase==P::Receiving&&reboot.state(6000)==Ap01RebootState::Idle);
        }
        CHECK(!disk.handles);
    }
}
static void runtimeReporting(){
    Disk disk;auto record=initial();install(disk,0,record);Ap01SetJournal journal(disk.ops(),mac);CHECK(journal.load()==R::Ok);
    Ap01AppWriteGate gate;Ap01AppReboot reboot;Ap01ManifestLimits limits{};limits.apps=8;
    Ap01SetService service(disk.ops(),journal,gate,reboot,limits,mac,11,4096);
    Ap01RuntimeSnapshot snapshot;service.runtime(&snapshot,[](void *p){return *(Ap01RuntimeSnapshot *)p;});
    Ap01HttpRequest request{};request.method="GET";request.path="/api/app/status";
    NativeJsonAllocator allocator;JsonDocument doc(&allocator);
    auto read=[&](){auto reply=service.handle(request,"owner",100);CHECK(reply.status==200);
        CHECK(!deserializeJson(doc,reply.bytes.c_str()));CHECK(doc["runtime_reporting"].as<bool>());};
    read();CHECK(doc["limits"]["ram_bytes"].as<uint64_t>()==limits.ram_bytes&&doc["storage_reserve"].as<uint64_t>()==4096);CHECK(!strcmp(doc["runtime"]["boot_state"],"pending")&&doc["runtime"]["running"].size()==0);
    disk.freeBytes=123456;read();CHECK(doc["storage"]["available"].as<bool>());
    CHECK(doc["storage"]["total_bytes"].as<uint64_t>()==(1u<<26));
    CHECK(doc["storage"]["used_bytes"].as<uint64_t>()==(1u<<26)-123456);
    CHECK(doc["storage"]["free_bytes"].as<uint64_t>()==123456);
    Ap01Manifest running{};running.count=2;running.sequence=42;running.digest[0]=9;
    running.order[0]=1;running.order[1]=0;
    strcpy(running.entries[0].id,"unstarted");strcpy(running.entries[1].id,"actual");strcpy(running.entries[1].version,"running-v1");
    running.entries[1].digest[0]=10;snapshot.manifest=&running;snapshot.attempted=true;snapshot.started=1;snapshot.failed=0;
    read();CHECK(!strcmp(doc["runtime"]["boot_state"],"partial_failed")&&!doc["runtime"]["complete"].as<bool>());
    CHECK(doc["runtime"]["version"].as<unsigned>()==42&&doc["candidate_version"].as<unsigned>()==1);
    CHECK(doc["runtime"]["running"].size()==1&&!strcmp(doc["runtime"]["running"][0]["app_id"],"actual"));
    CHECK(doc["runtime"]["running"][0]["health"].isNull());
    snapshot.started=2;snapshot.complete=true;snapshot.failed=UINT32_MAX;snapshot.health.count=2;
    snapshot.health.state=Ap01SupervisorState::Healthy;snapshot.health.sampled_at=99;
    read();CHECK(doc["runtime"]["running"].size()==2&&doc["runtime"]["complete"].as<bool>());
    CHECK(doc["runtime"]["running"][0]["health"].as<int>()==0&&doc["runtime"]["failed_index"].isNull());
    snapshot.health.fault=Ap01SupervisorFault::AppFailed;snapshot.health.fault_health=-107;
    snapshot.health.health[1]=-108;read();
    CHECK(doc["runtime"]["fault_health"].as<int>()==-107&&doc["runtime"]["running"][0]["health"].as<int>()==-108);
    snapshot.health.health[1]=0;read();CHECK(doc["runtime"]["fault_health"].as<int>()==-107);
    snapshot={};snapshot.attempted=true;read();CHECK(!strcmp(doc["runtime"]["boot_state"],"failed"));
}
static void httpParsing(){
    Ap01HttpRequest request{};request.method="GET";request.path="/api/app/status";request.length=0;
    const char *device="010203040506";Ap01SetHttpCommand command;
    CHECK(ap01ParseSetHttp(request,device,command)==200&&command.action==Ap01SetHttpAction::Status);
    request.path="/api/app/update/unknown";CHECK(ap01ParseSetHttp(request,device,command)==404);
    request.path="/api/app/update/begin";CHECK(ap01ParseSetHttp(request,device,command)==405);
    request.method="POST";request.deviceMac=device;request.requestId="01000000000000000000000000000000";
    uint8_t body[128]{};memcpy(body,"ASB\0",4);body[4]=1;body[6]=64;body[48]=64;
    request.body=body;request.length=sizeof(body);request.contentType="application/octet-stream";
    CHECK(ap01ParseSetHttp(request,device,command)==200&&command.length==64&&command.bytes==body+64);
    for(unsigned i=52;i<64;++i){body[i]=1;CHECK(ap01ParseSetHttp(request,device,command)==400&&!command.bytes);body[i]=0;}
    body[8]=1;CHECK(ap01ParseSetHttp(request,device,command)==400);body[40]=1;
    CHECK(ap01ParseSetHttp(request,device,command)==200&&command.expectedVersion==1);
    request.length=3649;CHECK(ap01ParseSetHttp(request,device,command)==413);request.length=128;
    body[48]=63;CHECK(ap01ParseSetHttp(request,device,command)==400);body[48]=64;
    request.deviceMac="AABBCCDDEEFF";CHECK(ap01ParseSetHttp(request,device,command)==400);request.deviceMac=device;
    request.method="PUT";request.path="/api/app/package/7/chunk";request.offset="0";
    uint8_t digest[32];syncSha256(body,sizeof(body),digest);char text[65];const char *hex="0123456789abcdef";
    for(unsigned i=0;i<32;++i){text[2*i]=hex[digest[i]>>4];text[2*i+1]=hex[digest[i]&15];}text[64]=0;request.chunkSha256=text;
    CHECK(ap01ParseSetHttp(request,device,command)==200&&command.index==7&&command.offset==0);
    for(const char *offset: {"-1","+1","01","4294967296","4294967295","1x",""}){request.offset=offset;CHECK(ap01ParseSetHttp(request,device,command)==400);}
    request.offset="4294967167";CHECK(ap01ParseSetHttp(request,device,command)==200);request.offset="0";
    body[100]^=1;CHECK(ap01ParseSetHttp(request,device,command)==400);body[100]^=1;
    request.path="/api/app/package/8/chunk";CHECK(ap01ParseSetHttp(request,device,command)==404);
    request.path="/api/app/package/07/chunk";CHECK(ap01ParseSetHttp(request,device,command)==404);
    request.path="/api/app/package/7/ready";request.method="POST";request.length=0;
    CHECK(ap01ParseSetHttp(request,device,command)==200&&command.action==Ap01SetHttpAction::Ready);
    request.requestId="00000000000000000000000000000000";CHECK(ap01ParseSetHttp(request,device,command)==400);
}
// Pipe-driven protocol peer for the Python CLI. Executes production transaction
// and HTTP code, but injects health and models reboot; it does not execute Apps.
static uint32_t modelU32(const uint8_t *p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
static uint64_t modelU64(const uint8_t *p){return uint64_t(modelU32(p))|uint64_t(modelU32(p+4))<<32;}
static std::vector<uint8_t> modelHex(const std::string &s){
    CHECK(!(s.size()&1));std::vector<uint8_t> out(s.size()/2);
    auto nibble=[](char c){CHECK((c>='0'&&c<='9')||(c>='a'&&c<='f'));return c<='9'?c-'0':c-'a'+10;};
    for(size_t i=0;i<out.size();++i)out[i]=uint8_t(nibble(s[2*i])*16+nibble(s[2*i+1]));return out;
}
static int httpPeer(){
    struct Boot {
        Disk &disk;Ap01ManifestLimits limits{8,1u<<24,1u<<24,1u<<24,1u<<24,32,256,127,1u<<28,0};
        Ap01AppWriteGate gate;Ap01AppReboot reboot;Ap01SetJournal journal;
        Ap01SetService service;Ap01Manifest running;Ap01RuntimeSnapshot runtime;
        LittleFSClass fs;std::unique_ptr<Ap01Maintenance> maintenance;bool held=false;
        Boot(Disk &d,uint64_t id,uint32_t &now,bool fail,const std::vector<uint8_t> *observed=nullptr):disk(d),journal(d.ops(),mac),
            service(d.ops(),journal,gate,reboot,limits,mac,id,4096),fs(d.ops(),"/resource/maintenance-test"){
            auto result=journal.load();CHECK(result==R::Ok||result==R::Empty);
            if(observed){
                const auto &bytes=*observed;CHECK(bytes.size()==912&&!memcmp(bytes.data(),"ARV\0\x01\0\0\0",8));
                const auto *raw=bytes.data();const auto *record=journal.current();CHECK(record);
                CHECK(record->phase==P::Succeeded||record->phase==P::RecoveryRequired);
                bool approved=record->phase==P::Succeeded;
                const auto *digest=record->newDigest;
                uint64_t version=record->newVersion;
                CHECK(modelU64(raw+8)==id&&id==record->trialBoot);
                CHECK(modelU64(raw+16)==version&&!memcmp(raw+48,digest,32));
                CHECK(modelU32(raw+32)==1&&modelU32(raw+36)==unsigned(approved?Ap01SupervisorState::Healthy:Ap01SupervisorState::Fault)&&bool(modelU32(raw+40))!=approved);
                if(version){Ap01AppSetFiles files(disk.ops());auto path=digestPath("/resource/app-store/manifests/",digest,".amf");
                    CHECK(files.stage(path.c_str(),digest,limits,1u<<24)==Ap01SetFilesResult::Ready);
                    CHECK(ap01ReadManifest(files.reader(),limits,running)==Ap01ManifestError::Ok);}
                CHECK(modelU32(raw+24)==running.count&&modelU32(raw+28)==running.count);
                runtime.manifest=&running;runtime.complete=true;runtime.attempted=true;runtime.started=modelU32(raw+28);
                runtime.health.state=Ap01SupervisorState(modelU32(raw+36));runtime.health.count=modelU32(raw+24);
                runtime.health.sampled_at=modelU32(raw+44);now=runtime.health.sampled_at;
                for(unsigned i=0;i<running.count;++i){unsigned at=80+104*i;
                    CHECK(!memcmp(raw+at,running.entries[i].id,32)&&!memcmp(raw+at+32,running.entries[i].version,32));
                    CHECK(!memcmp(raw+at+64,running.entries[i].digest,32)&&modelU32(raw+at+100)==running.order[i]);
                    if(approved)CHECK(modelU32(raw+at+96)==0);runtime.health.health[i]=int32_t(modelU32(raw+at+96));}
            }else{
            Ap01SetSelector selector(journal,id);
            auto selected=selector.select(this,[](void *p,const uint8_t *digest,uint64_t version){auto &b=*(Boot *)p;
                Ap01AppSetFiles files(b.disk.ops());auto path=digestPath("/resource/app-store/manifests/",digest,".amf");
                return files.stage(path.c_str(),digest,b.limits,1u<<24)==Ap01SetFilesResult::Ready&&files.version()==version&&
                    ap01ReadManifest(files.reader(),b.limits,b.running)==Ap01ManifestError::Ok;});
            if(selected.mode!=Ap01SetBootMode::Maintenance){
                runtime.manifest=&running;runtime.attempted=true;
                if(fail&&selected.mode==Ap01SetBootMode::Trial){selector.failed(5);runtime.health.state=Ap01SupervisorState::Fault;}
                else {
                    selector.beginObservation(now);
                    CHECK(selector.observe(now,true,false)==Ap01SetHealthDecision::Approved);
                    runtime.complete=true;runtime.started=running.count;
                    runtime.health.state=Ap01SupervisorState::Healthy;runtime.health.count=running.count;runtime.health.sampled_at=now;
                }
            }
            }
            service.runtime(&runtime,[](void *p){return *(Ap01RuntimeSnapshot *)p;});service.tick(now);
            Ap01MaintenancePort port{};port.context=this;
            port.deviceCode=[](void *,char code[9]){memcpy(code,"01234567",9);return 0;};
            port.enterOperation=[](void *p){auto &b=*(Boot *)p;if(b.held)return false;b.held=true;return true;};
            port.leaveOperation=[](void *p){auto &b=*(Boot *)p;CHECK(b.held);b.held=false;};
            port.appUpdate=[](void *p,const Ap01HttpRequest &request,const char *principal,uint64_t time){auto &b=*(Boot *)p;
                CHECK(b.held);return b.service.handle(request,principal,uint32_t(time));};
            maintenance.reset(new Ap01Maintenance(fs,port,{},"010203040506",id));CHECK(maintenance->begin());
        }
    };
    Disk disk;disk.cut=1024;uint64_t identity=11;uint32_t now=0;bool failNext=false;
    auto boot=std::unique_ptr<Boot>(new Boot(disk,identity,now,false));std::string line;
    while(std::getline(std::cin,line)){
        if(line=="FAIL_TRIAL"){failNext=true;std::cout<<"OK"<<std::endl;continue;}
        if(line.rfind("APPLY ",0)==0){
            auto split=line.find(' ',6);CHECK(split!=std::string::npos);
            auto saved=modelHex(line.substr(6,split-6)),observed=modelHex(line.substr(split+1));
            CHECK(saved.size()==648&&observed.size()==912&&modelU64(observed.data()+8)>identity);
            const auto *before=boot->journal.current();CHECK(before&&before->phase==P::SwitchPending);
            Disk candidate;candidate.cut=1024;
            for(unsigned i=0;i<2;++i){auto n=modelU32(saved.data()+4*i);CHECK(n==320);candidate.files[paths[i]]={saved.begin()+8+320*i,saved.begin()+8+320*i+n};}
            Ap01SetJournal imported(candidate.ops(),mac);CHECK(imported.load()==R::Ok);const auto *after=imported.current();
            CHECK(after&&after->sequence>before->sequence&&(after->phase==P::Succeeded||after->phase==P::RecoveryRequired));
            CHECK(!memcmp(before->transaction,after->transaction,16)&&!memcmp(before->requestDigest,after->requestDigest,32));
            CHECK(!memcmp(before->newDigest,after->newDigest,32)&&!memcmp(before->oldDigest,after->oldDigest,32));
            CHECK(before->oldVersion==after->oldVersion&&before->newVersion==after->newVersion&&before->changedBytes==after->changedBytes);
            CHECK(before->changedMask==after->changedMask&&before->readyMask==after->readyMask&&!memcmp(before->received,after->received,sizeof(before->received)));
            CHECK(!strcmp(before->principal,after->principal)&&after->trialStarts==1&&after->cleanupPending);
            boot.reset();for(unsigned i=0;i<2;++i)disk.files[paths[i]]=candidate.files[paths[i]];
            identity=modelU64(observed.data()+8);failNext=false;
            boot.reset(new Boot(disk,identity,now,false,&observed));
            std::cout<<"OK"<<std::endl;continue;
        }
        // Export exact durable model bytes before advancing the reboot clock.
        // A fresh RV32 guest can consume these without fabricating a journal.
        if(line=="SNAPSHOT"){
            CHECK(!disk.handles);std::cout<<"{";bool first=true;const char *hex="0123456789abcdef";
            for(const auto &file:disk.files){
                if(file.second.empty())continue;
                CHECK(file.first.find_first_of("\\\"\n\r")==std::string::npos);
                if(!first)std::cout<<",";first=false;std::cout<<"\""<<file.first<<"\":\"";
                for(unsigned char c:file.second)std::cout<<hex[c>>4]<<hex[c&15];std::cout<<"\"";
            }
            std::cout<<"}"<<std::endl;continue;
        }
        now+=1000;bool restart=false;boot->reboot.tick(now,&restart,[](void *p){*(bool *)p=true;});
        if(restart){boot.reset();boot.reset(new Boot(disk,++identity,now,failNext));failNext=false;}
        struct Wire {std::string input,output;size_t at=0;} wire;
        CHECK(!(line.size()&1));for(size_t i=0;i<line.size();i+=2){unsigned n=0;CHECK(sscanf(line.substr(i,2).c_str(),"%2x",&n)==1);wire.input+=char(n);}
        Ap01Stream stream{&wire,[](void *p,uint8_t *out,size_t n,uint64_t){auto &w=*(Wire *)p;
            n=std::min(n,std::min(size_t(31),w.input.size()-w.at));memcpy(out,w.input.data()+w.at,n);w.at+=n;return int(n);},
            [](void *p,const uint8_t *bytes,size_t n,uint64_t){auto &w=*(Wire *)p;n=std::min(n,size_t(29));w.output.append((const char *)bytes,n);return int(n);}};
        bool sent=ap01ServeMaintenanceHttp(*boot->maintenance,stream,now,now+5000);
        boot->maintenance->afterResponse(sent);CHECK(sent&&!boot->held);boot->service.tick(now);
        const char *hex="0123456789abcdef";for(unsigned char c:wire.output)std::cout<<hex[c>>4]<<hex[c&15];std::cout<<std::endl;
    }
    return 0;
}
int main(int argc,char **argv){if(argc==2&&!strcmp(argv[1],"--http-peer"))return httpPeer();CHECK(argc==4);httpParsing();runtimeReporting();httpService(argv[1],argv[2],argv[3]);fullTransactions(argv[1],argv[2],argv[3]);cleanup();cancellation();publication(argv[1]);manifestPublication(argv[2]);beginPlanning();codec();torn();recovery();corrupt();selection();observation();rebootScheduling();downloads();printf("AUT: %u checks; journal faults, publication, begin/commit/cancel/cleanup, single/batch success and failure containment passed\n",checks);}
