#include "native_app_set.h"
#include "native_exec_memory.h"
#include "native_app_file_boot.h"
#include <map>
#include <string>
#include "model_platform.h"
#include "native_vfs.h"
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

static std::vector<uint8_t> file(const char *path){
    std::ifstream f(path,std::ios::binary);assert(f);
    return {std::istreambuf_iterator<char>(f),{}};
}
static bool read(void *p,uint32_t at,uint8_t *out,uint32_t n){
    auto &v=*(std::vector<uint8_t> *)p;if(uint64_t(at)+n>v.size())return false;
    memcpy(out,v.data()+at,n);return true;
}
static AppPackageReader reader(std::vector<uint8_t> &v){return {&v,uint32_t(v.size()),read};}
struct Instance {
    const Ap01PlatformApi *api=nullptr;void *context=nullptr;
    ap01_screen_slot slots[1]{};ap01_page pages[1]{};
    unsigned ticks=0,events=0;
};
static Instance instances[2];
static unsigned starts=0,mode=0;
static void pagePoll(void *,uint32_t){}
static void tick(void *p){++((Instance *)p)->ticks;}
static void event(void *,void *){}
static int32_t attach(Instance &s){return s.api->ui.attach(s.context,&s,s.slots,s.pages,1,pagePoll,tick,event);}
static int32_t start(const Ap01PlatformApi *api,void *context,void **out){
    assert(starts<2&&ap01Model.maintenanceStarts==1);
    auto &s=instances[starts++];s.api=api;s.context=context;*out=&s;
    assert(attach(s)==0);
    assert(!strcmp(api->ui.app->app_id,starts==1?"codex_status":"z_probe"));
    return mode==3&&starts==2?AP01_APP_FAILED:AP01_APP_OK;
}
static int32_t appEvent(void *p,uint32_t kind,const void *,uint32_t){
    auto &s=*(Instance *)p;++s.events;
    return kind==3?attach(s):AP01_APP_OK;
}
static bool startupPending=false;
static int32_t health(void *){return startupPending?AP01_APP_PENDING:AP01_APP_OK;}
struct Store {
    std::vector<uint8_t> packages[2],images[2];
    unsigned opens=0,closes=0,reserves=0,publishes=0;
    static bool open(void *p,const Ap01ManifestEntry &entry,AppPackageReader &out){
        auto &s=*(Store *)p;unsigned i=!strcmp(entry.id,"z_probe");
        out=reader(s.packages[i]);++s.opens;return true;
    }
    static void close(void *p,AppPackageReader &r){++((Store *)p)->closes;r={};}
    static bool reserve(void *p,const AppPackageView &view,Ap01BootMemory &out){
        auto &s=*(Store *)p;assert(s.reserves<2);unsigned i=s.reserves++;
        auto &v=s.images[i];v.resize(view.image_bytes+view.bss_bytes);
        out={v.data(),uint32_t(v.size()),0xa8000000+i*0x40000};return true;
    }
    static bool publish(void *p,const Ap01BootMemory &,const AppPackageView &,Ap01AppEntries &out){
        auto &s=*(Store *)p;++s.publishes;out={start,appEvent,health};
        return !(mode==2&&s.publishes==2);
    }
};

struct Disk {
    std::map<std::string,std::vector<uint8_t>> files;
    std::vector<uint8_t> *current=nullptr;
    unsigned position=0,opens=0,closes=0,scenario=0;bool worker=true;
    static int open(void *p,const char *path,unsigned flags){
        auto &s=*(Disk *)p;assert(s.worker&&!s.current);
        if(flags==1)s.files[path].clear();
        auto it=s.files.find(path);if(it==s.files.end())return -1;
        s.current=&it->second;s.position=0;++s.opens;return 10;
    }
    static int close(void *p,int fd){auto &s=*(Disk *)p;assert(s.worker&&fd==10&&s.current);
        s.current=nullptr;++s.closes;return s.scenario==6?-1:0;}
    static int32_t size(void *p,int fd){auto &s=*(Disk *)p;assert(s.worker&&fd==10&&s.current);return int32_t(s.current->size());}
    static int read(void *p,int fd,void *out,size_t n){
        auto &s=*(Disk *)p;assert(s.worker&&fd==10&&s.current);
        if(s.scenario==5&&s.position>=40)return -1;
        if(s.scenario==4&&n>7)n=7;
        if(n>s.current->size()-s.position)n=s.current->size()-s.position;
        memcpy(out,s.current->data()+s.position,n);s.position+=unsigned(n);return int(n);
    }
    void add(const std::vector<uint8_t> &v){
        const char *hex="0123456789abcdef";std::string path="/resource/app-store/packages/";
        for(unsigned i=192;i<224;++i){path+=hex[v[i]>>4];path+=hex[v[i]&15];}
        files[path+".apx"]=v;
    }
    Ap01VfsOps io(){Ap01VfsOps ops{};ops.context=this;ops.open=open;ops.close=close;ops.read=read;ops.size=size;
        ops.exists=[](void *p,const char *path){auto &s=*(Disk*)p;assert(s.worker);return int(s.files.count(path));};
        ops.write=[](void *p,int fd,const void *data,size_t n){auto &s=*(Disk*)p;assert(s.worker&&fd==10&&s.current);
            auto b=(const uint8_t*)data;s.current->assign(b,b+n);return s.scenario==20?-1:int(n);};return ops;}
};
static void bundleModelFiles(){
    ap01Model={};auto io=ap01RomVfs();const char *incoming="/fixture/bundle/incoming.bin",*content="/fixture/bundle/content.bin";
    assert(io.open(io.context,incoming,1)<0); // UI identity cannot mutate.
    ap01Model.threadIdentity=2;
    int writer=io.open(io.context,incoming,1);assert(writer>=0);
    const uint8_t payload[]={1,2,3,4};uint8_t out[8]{};
    assert(io.write(io.context,writer,payload,4)==4&&io.write(io.context,writer,nullptr,0)==0);
    assert(io.rename(io.context,incoming,content)<0&&io.close(io.context,writer)==0);
    assert(io.rename(io.context,incoming,content)==0);
    int first=io.open(io.context,content,0),second=io.open(io.context,content,0),append=io.open(io.context,content,2);
    assert(first>=0&&second>=0&&append>=0);
    assert(io.read(io.context,first,out,2)==2&&out[0]==1&&out[1]==2);
    assert(io.read(io.context,second,out,4)==4&&!memcmp(out,payload,4));
    assert(io.write(io.context,first,payload,1)<0);
    assert(io.write(io.context,append,payload,4)==4&&io.size(io.context,first)==8);
    assert(io.seek(io.context,first,-1,2)==7&&io.read(io.context,first,out,2)==1&&out[0]==4);
    assert(io.seek(io.context,first,1,2)<0&&io.seek(io.context,first,-9,2)<0);
    assert(io.remove(io.context,content)<0);
    assert(io.close(io.context,first)==0&&io.close(io.context,second)==0&&io.close(io.context,append)==0);
    assert(io.remove(io.context,content)==0&&io.exists(io.context,content)==0);
    writer=io.open(io.context,"/fixture/bindings.pending",1);assert(writer>=0);
    uint8_t excess[513]{};assert(io.write(io.context,writer,excess,sizeof(excess))<0&&io.size(io.context,writer)==0);
    assert(io.close(io.context,writer)==0);
    puts("Bundle model VFS: independent read/append cursors, seek, close-before-rename/remove, UI and size limits passed");
}
static uintptr_t execAddress=0;static unsigned execAllocations=0,execReleases=0;
static void *fakeExecAllocate(size_t){++execAllocations;return (void *)execAddress;}
static void fakeExecRelease(void *){++execReleases;}
static void executableMemory(){
    AppPackageView view{};view.abi_version=3;view.image_bytes=64;view.text_bytes=32;view.bss_bytes=32;
    Ap01NativeExecMemory memory(222,fakeExecAllocate,fakeExecRelease);auto port=memory.port();
    Ap01BootMemory out{};
    for(uintptr_t address:{uintptr_t(0),uintptr_t(0x6302f270),uintptr_t(0xa83fffc0),uintptr_t(0xa8400000)}){
        execAddress=address;assert(!port.reserve(port.context,view,out));assert(!out.bytes&&!memory.retainedImages());
    }
    assert(execAllocations==4&&execReleases==3);
    execAddress=0xa8000003;assert(port.reserve(port.context,view,out));
    assert(out.base==0xa8000010&&out.capacity==96&&memory.retainedBytes()==111);
    auto first=out;execAddress=0xa8000100;assert(port.reserve(port.context,view,out));
    assert(first.base==0xa8000010&&memory.retainedImages()==2&&execReleases==3);
    unsigned calls=execAllocations;assert(!port.reserve(port.context,view,out)&&execAllocations==calls);
    Ap01NativeExecMemory other(4096,fakeExecAllocate,fakeExecRelease);auto p=other.port();
    view.bss_bytes=UINT32_MAX;assert(!p.reserve(p.context,view,out));view.bss_bytes=32;
    view.abi_version=2;assert(!p.reserve(p.context,view,out));view.abi_version=3;
    for(unsigned i=0;i<8;++i){execAddress=0xa8010000+256*i;assert(p.reserve(p.context,view,out));}
    assert(!p.reserve(p.context,view,out));
    Ap01AppEntries entries{};assert(!p.publish(p.context,first,view,entries));
    view.entries[0]=31;assert(!p.publish(p.context,out,view,entries));assert(!entries.start);
    puts("native execution memory: aligned retained images, ROM RAM bounds, overflow, budgets, allocation failure and ownership checks passed");
}
int main(int argc,char **argv){
    executableMemory();
    bundleModelFiles();
    assert(argc==4);auto manifest=file(argv[1]);auto real=file(argv[2]),peer=file(argv[3]);
    Ap01ManifestLimits limits{8,1u<<24,1u<<23,1u<<23,1u<<20,16,32,127,1u<<25,1u<<20};
    for(mode=0;mode<4;++mode){
        ap01Model={};starts=0;instances[0]=Instance{};instances[1]=Instance{};
        Store store;store.packages[0]=real;store.packages[1]=peer;
        if(mode==1)store.packages[1].back()^=1;
        Ap01NativeAppSet set(19,{&store,Store::open,Store::close},{&store,nullptr,Store::reserve,Store::publish});
        assert(!set.writes(true)&&set.writesDrained());
        assert(set.shared().bindWindow((void *)1,ap01ModelStock));
        assert(set.boot(reader(manifest),manifest.data()+32,limits)==Ap01AppSetResult::Waiting);
        assert(!store.opens&&!starts&&!store.reserves);
        assert(set.shared().startMaintenance());
        auto result=set.boot(reader(manifest),manifest.data()+32,limits);
        assert(store.opens==store.closes);
        assert(set.boot(reader(manifest),manifest.data()+32,limits)==Ap01AppSetResult::AlreadyAttempted);
        if(mode==1){assert(result==Ap01AppSetResult::Packages&&!starts&&!store.reserves);continue;}
        if(mode>=2){
            assert(result==Ap01AppSetResult::Start&&set.execution().startedCount()==1);
            assert(store.reserves==2&&!store.images[0].empty()&&!store.images[1].empty());
            assert(set.execution().health()==AP01_APP_FAILED);
            Ap01NativeAppShared::poll(&set.shared());assert(instances[0].ticks==1);
            assert(ap01Model.listening);continue;
        }
        assert(result==Ap01AppSetResult::Started&&starts==2&&set.shared().registered()==2);
        assert(set.execution().startedCount()==2&&set.execution().health()==AP01_APP_OK);
        assert(instances[0].api->ui.host==instances[1].api->ui.host);
        assert(set.writes(true));
        auto &instance=instances[0];auto *api=instance.api;
        assert(api->abi_version==AP01_APP_ABI_VERSION&&api->struct_bytes==sizeof(*api));
        int32_t scopeResult=123;
        auto mutation=[](void *p)->int32_t{
            auto &s=*(Instance *)p;std::string path=std::string(s.api->private_root)+"/scope";
            auto &f=s.api->files;assert(f.mkdir(f.context,path.c_str())==0);
            int32_t nested=99;
            assert(s.api->write_scope(s.context,[](void *)->int32_t{assert(false);return 0;},
                nullptr,&nested)==AP01_APP_PENDING&&nested==99);
            ap01Model.threadIdentity=2;assert(f.mkdir(f.context,path.c_str())<0);
            ap01Model.threadIdentity=1;return -7;
        };
        ap01Model.allowMkdir=true;unsigned mkdirBefore=ap01Model.mkdirCalls;
        ap01Model.busy=true;
        assert(api->write_scope(instance.context,mutation,&instance,&scopeResult)==AP01_APP_PENDING);
        assert(scopeResult==123&&ap01Model.mkdirCalls==mkdirBefore);
        ap01Model.busy=false;ap01Model.threadIdentity=0;
        assert(api->write_scope(instance.context,mutation,&instance,&scopeResult)==AP01_APP_PENDING&&scopeResult==123);
        ap01Model.threadIdentity=1;
        assert(api->write_scope(instance.context,mutation,&instance,&scopeResult)==AP01_APP_OK);
        assert(scopeResult==-7&&ap01Model.mkdirCalls==mkdirBefore+1);
        assert(api->write_scope(instance.context,nullptr,nullptr,&scopeResult)==AP01_APP_INVALID);
        ap01Model.allowMkdir=false;
        auto &coordinated=set.shared().transactionGate();
        assert(coordinated.enter());coordinated.leave();
        ap01Model.busy=true;assert(!coordinated.enter()&&coordinated.writable());
        ap01Model.busy=false;assert(coordinated.enter());coordinated.leave();
        for(auto &s:instances){assert(s.api->writes_allowed(s.context)==1);
            assert(!((Ap01NativeAppPlatform *)s.context)->writes(false));}
        assert(set.writes(false)&&set.writesDrained());
        for(auto &s:instances)assert(s.api->writes_allowed(s.context)==0);
        assert(instances[0].api->files.context!=instances[1].api->files.context);
        assert(!strcmp(instances[1].api->private_root,"/resource/apps/z_probe"));
        Ap01NativeAppShared::poll(&set.shared());assert(instances[0].ticks==1&&instances[1].ticks==1);
        ap01Model.eventCode=0x29;ap01Model.eventTarget=(void *)1;
        ap01Model.window->event(ap01Model.window->context,(void *)1);
        assert(!set.shared().root());
        assert(set.shared().bindWindow((void *)2,ap01ModelStock));
        assert(set.shared().registered()==2&&instances[0].events==1&&instances[1].events==1);
        assert(instances[0].api->ui.window->win==(void *)2&&instances[1].api->ui.window->win==(void *)2);
        assert(starts==2&&ap01Model.maintenanceStarts==1);
        Ap01NativeAppShared::poll(&set.shared());assert(instances[0].ticks==2&&instances[1].ticks==2);
    }
    for(unsigned fault=0;fault<15;++fault){
        ap01Model={};starts=0;mode=0;instances[0]=Instance{};instances[1]=Instance{};
        Store backend;Disk disk;disk.scenario=fault;if(fault==12)mode=3;
        disk.files["/resource/app-store/current.amf"]=manifest;disk.add(real);disk.add(peer);
        if(fault>=13){
            auto files=disk.files;
            for(const auto &item:files)if(item.first.size()>4&&item.first.substr(item.first.size()-4)==".apx"){
                if(fault==14&&item.second==peer)continue;
                disk.files[item.first+"2"]=item.second;disk.files.erase(item.first);
            }
        }
        if(fault==1)disk.files.erase("/resource/app-store/current.amf");
        if(fault==2)for(auto it=disk.files.begin();it!=disk.files.end();++it)if(it->second==peer){disk.files.erase(it);break;}
        if(fault==3)for(auto &item:disk.files)if(item.second==peer)item.second.back()^=1;
        if(fault==11)disk.files["/resource/app-store/current.amf"].resize(63);
        auto budget=limits;if(fault==10)budget.ram_bytes=100;
        Ap01BootPort port=fault==9?Ap01BootPort{}:Ap01BootPort{&backend,nullptr,Store::reserve,Store::publish};
        Ap01NativeAppFileBoot boot(29,disk.io(),port,budget,fault==7?1:1u<<22);
        assert(boot.set().shared().bindWindow((void *)1,ap01ModelStock));
        assert(!boot.stage("/resource/app-store/current.amf")&&!disk.opens);
        assert(boot.set().shared().startMaintenance());
        uint8_t expected[32];memcpy(expected,manifest.data()+32,32);if(fault==8)expected[0]^=1;
        assert(!boot.runtime().attempted&&!boot.runtime().manifest);
        bool staged=boot.stage("/resource/app-store/current.amf",expected);
        assert(!starts&&!backend.reserves&&disk.opens==disk.closes&&!disk.current);
        assert(staged==(fault==0||fault==4||fault==9||fault==12));
        assert(!boot.stage("/resource/app-store/current.amf",expected));
        disk.worker=false;disk.files.clear(); // UI must only read the immutable snapshot.
        Ap01NativeAppShared::poll(&boot.set().shared());
        if(staged&&fault!=9&&fault!=12){
            assert(boot.result()==Ap01AppSetResult::Started&&starts==2&&backend.reserves==2);
            auto runtime=boot.runtime();assert(runtime.attempted&&runtime.complete&&runtime.started==2&&runtime.manifest);
            assert(!memcmp(runtime.manifest->digest,manifest.data()+32,32));
        }else if(fault==12){auto runtime=boot.runtime();
            assert(runtime.attempted&&!runtime.complete&&runtime.started==1&&runtime.failed==1&&runtime.manifest);
            assert(boot.result()==Ap01AppSetResult::Start&&starts==2);
        }else {auto runtime=boot.runtime();assert(runtime.attempted&&!runtime.complete&&!runtime.started&&!runtime.manifest);}
        if(!staged||fault==9)assert(!starts&&ap01Model.listening);
        if(fault==9)assert(boot.result()==Ap01AppSetResult::Start);
        boot.monitor(uint32_t(ap01Model.now));
        if(starts&&fault!=12){
            assert(boot.status().state==Ap01SupervisorState::Healthy&&boot.status().count==2);
            ap01Model.now+=5001;boot.monitor(uint32_t(ap01Model.now));
            assert(boot.status().fault==Ap01SupervisorFault::UiStale);
        }else assert(boot.status().fault==Ap01SupervisorFault::Boot);
        if(!starts){
            ap01Model.busy=true;ap01Model.activeChild=7;ap01Model.eventCode=0x11;ap01Model.eventKey=0x13;
            ap01Model.window->event(ap01Model.window->context,(void *)1);
            assert(ap01Model.stockEvents==1); // Maintenance-only native navigation stays usable.
        }
        assert(disk.opens==disk.closes);
    }
    for(unsigned fault=0;fault<5;++fault){
        ap01Model={};starts=0;mode=0;instances[0]=Instance{};instances[1]=Instance{};
        Store backend;Disk disk;disk.add(real);disk.add(peer);
        std::string path="/resource/app-store/manifests/";const char *hex="0123456789abcdef";
        for(unsigned i=32;i<64;++i){path+=hex[manifest[i]>>4];path+=hex[manifest[i]&15];}
        if(fault!=3)disk.files[path+".amf"]=manifest;
        Ap01SetRecord record{};record.sequence=1;record.phase=fault==4?Ap01SetPhase::Succeeded:Ap01SetPhase::SwitchPending;
        for(unsigned i=0;i<8;++i)record.newVersion|=uint64_t(manifest[16+i])<<(i*8);
        if(fault==2)++record.newVersion;
        memcpy(record.newDigest,manifest.data()+32,32);record.mac[0]=1;record.transaction[0]=1;record.requestDigest[0]=1;
        strcpy(record.principal,"owner");record.changedMask=record.readyMask=3;record.changedBytes=real.size()+peer.size();
        if(fault==4){record.trialStarts=1;record.trialBoot=28;}
        uint8_t bytes[320];assert(ap01EncodeSetRecord(record,bytes));
        disk.files["/resource/app-store/journal.0"]={bytes,bytes+320};
        Ap01SetJournal journal(disk.io(),record.mac);assert(journal.load()==Ap01SetJournalResult::Ok);
        Ap01SetSelector selector(journal,29);
        Ap01NativeAppFileBoot boot(29,disk.io(),{&backend,nullptr,Store::reserve,Store::publish},limits,1u<<22);
        assert(boot.set().shared().bindWindow((void*)1,ap01ModelStock));
        assert(boot.set().shared().startMaintenance());
        if(fault==1)disk.scenario=20;
        auto selected=boot.stageSelected(selector);
        assert(!starts&&!backend.reserves&&disk.opens==disk.closes);
        assert(selected.mode==(fault==4?Ap01SetBootMode::Stable:fault==0?Ap01SetBootMode::Trial:Ap01SetBootMode::Maintenance));
        if(fault==0)assert(journal.current()->phase==Ap01SetPhase::TrialStarted);
        if(fault==1)assert(!journal.current());
        if(fault==2||fault==3)assert(journal.current()->phase==Ap01SetPhase::RecoveryRequired&&!selected.version);
        disk.worker=false;disk.files.clear();
        Ap01NativeAppShared::poll(&boot.set().shared());
        assert(starts==((fault==0||fault==4)?2u:0u));assert(boot.set().writesDrained());
        if(fault==0||fault==4){
            disk.worker=true;
            if(fault==4){
                startupPending=true;
                for(unsigned second=0;second<16;++second){
                    Ap01NativeAppShared::poll(&boot.set().shared());boot.monitor(uint32_t(ap01Model.now));
                    boot.healthSelected(selector,uint32_t(ap01Model.now));
                    for(auto &instance:instances)assert(instance.api->writes_allowed(instance.context)==0);
                    ap01Model.now+=1000;
                }
                startupPending=false;
            }
            for(unsigned second=0;second<=30;++second){
                Ap01NativeAppShared::poll(&boot.set().shared());boot.monitor(uint32_t(ap01Model.now));
                assert(boot.status().state==Ap01SupervisorState::Healthy);
                auto decision=boot.healthSelected(selector,uint32_t(ap01Model.now));
                assert(decision==Ap01SetHealthDecision::Approved);
                for(auto &instance:instances)assert(instance.api->writes_allowed(instance.context)==1);
                ap01Model.now+=1000;
            }
            assert(journal.current()->phase==Ap01SetPhase::Succeeded&&bool(journal.current()->cleanupPending)==(fault==0));
            auto &gate=boot.set().shared().transactionGate();
            assert(gate.hold(true));
            assert(boot.healthSelected(selector,uint32_t(ap01Model.now))==Ap01SetHealthDecision::Approved);
            assert(gate.held()&&!gate.writable());
            assert(gate.hold(false)&&!gate.writable());
            assert(boot.healthSelected(selector,uint32_t(ap01Model.now))==Ap01SetHealthDecision::Approved&&gate.writable());
            ap01Model.now+=5001;boot.monitor(uint32_t(ap01Model.now));
            assert(boot.healthSelected(selector,uint32_t(ap01Model.now))==Ap01SetHealthDecision::Approved);
            assert(gate.writable()&&boot.status().fault==Ap01SupervisorFault::UiStale);
            // A stale display never overrides a transaction hold.
            assert(gate.hold(true));
            boot.healthSelected(selector,uint32_t(ap01Model.now));
            assert(gate.held()&&!gate.writable());
            Ap01NativeAppShared::poll(&boot.set().shared());boot.monitor(uint32_t(ap01Model.now));
            assert(boot.status().state==Ap01SupervisorState::Healthy);
            assert(boot.healthSelected(selector,uint32_t(ap01Model.now))==Ap01SetHealthDecision::Approved);
            assert(gate.held()&&!gate.writable());
            assert(gate.hold(false));
            assert(boot.healthSelected(selector,uint32_t(ap01Model.now))==Ap01SetHealthDecision::Approved&&gate.writable());
            boot.workerFailed();
            Ap01NativeAppShared::poll(&boot.set().shared());boot.monitor(uint32_t(ap01Model.now));
            assert(boot.healthSelected(selector,uint32_t(ap01Model.now))==Ap01SetHealthDecision::Maintenance);
            assert(boot.set().writesDrained()&&boot.status().fault==Ap01SupervisorFault::Worker);
        }
    }
    puts("journal-selected files: real package preflight, durable trial before UI execution, lost ACK denial, version mismatch/missing candidate -> maintenance passed");
    puts("native collection: Manifest preflight -> per-App C tables -> shared host; root rebuild, partial failure retention, maintenance, reader ownership and 15 worker-file staging scenarios passed (host entries)");
}
