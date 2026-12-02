// Host ASan/UBSan only. Uses a complete real candidate as the stream fixture;
// flash callbacks are a private byte array, never a physical device.
#include "native_maintenance.h"
#include "network_log.h"
#ifndef AP01_MAINTENANCE_ONLY_TEST
#include "http.h"
#include "test_maintenance_app.h"
#include "local_json_allocator.h"
#include "v2_sync.h"
#include "v2_command_envelope.h"
#endif
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <assert.h>
#include <vector>
#include <string>
#include <fstream>
#include <iterator>

struct Disk {bool locked=false,loseRename=false,failSave=false,denyLock=false;Ap01Maintenance *maintenance=nullptr;unsigned random=0;char code[9]="01234567";};
void put32(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;++i)p[i]=uint8_t(n>>(8*i));}
int prepare(void *,const char *p){struct stat s;return stat(p,&s)||!S_ISDIR(s.st_mode)?-1:0;}
int openFile(void *,const char *p,unsigned m){return open(p,m?O_WRONLY|O_CREAT|(m==1?O_TRUNC:O_APPEND):O_RDONLY,0600);}
int closeFile(void *,int f){return close(f);}
int readFile(void *,int f,void *p,size_t n){return read(f,p,n);}
int writeFile(void *p,int f,const void *b,size_t n){if(((Disk *)p)->failSave)return -1;int r=write(f,b,n);return fsync(f)?-1:r;}
int32_t seekFile(void *,int f,int32_t n,unsigned w){return lseek(f,n,w);}
int32_t sizeFile(void *,int f){struct stat s;return fstat(f,&s)?-1:s.st_size;}
int exists(void *,const char *p){struct stat s;return stat(p,&s)?(errno==ENOENT?0:-1):1;}
int mkdirFile(void *,const char *p){return mkdir(p,0700);}
int removeFile(void *,const char *p){return unlink(p);}
int renameFile(void *p,const char *a,const char *b){int r=rename(a,b);if(!r&&((Disk *)p)->loseRename){((Disk *)p)->loseRename=false;return -1;}return r;}
int capacity(void *,const char *,uint64_t *t,uint64_t *u){*t=0x140000;*u=8192;return 0;}
bool randomBytes(void *p,uint8_t *out,size_t n){for(size_t i=0;i<n;++i)out[i]=++((Disk *)p)->random;return true;}
bool lock(void *p){auto &d=*(Disk *)p;if(d.denyLock)return false;assert(!d.locked);d.locked=true;return true;}
void unlock(void *p){auto &d=*(Disk *)p;assert(d.locked);d.locked=false;}
#ifndef AP01_MAINTENANCE_ONLY_TEST
bool systemBusy(void *p){auto *m=((Disk *)p)->maintenance;return m&&m->active();}
struct AttachedMaintenance:Ap01Maintenance {
    Disk &disk;
    AttachedMaintenance(LittleFSClass &fs,const Ap01MaintenancePort &port,Ap01Application &app,uint64_t boot,Disk &d)
        :Ap01Maintenance(fs,port,testMaintenanceBridge(app),"AABBCCDDEEFF",boot),disk(d){disk.maintenance=this;}
    ~AttachedMaintenance(){disk.maintenance=nullptr;}
};
#endif
bool present(void *,uint8_t *p,uint32_t){delete[] p;return true;}
struct Flash {
    std::vector<uint8_t> bytes;
    std::string expected;
    char build[33]="00000000000000000000000000000000";
    bool busy=false,failVerify=false,unknown=false;
    unsigned opens=0,writes=0,verifies=0,commits=0,closes=0,reboots=0;
    static bool isBusy(void *p){return ((Flash *)p)->busy;}
    static bool begin(void *p,uint32_t n){auto &f=*(Flash *)p;++f.opens;f.bytes.assign(n,255);return true;}
    static bool write(void *p,uint32_t at,const uint8_t *data,size_t n){auto &f=*(Flash *)p;assert(at+n<=f.bytes.size());memcpy(f.bytes.data()+at,data,n);if(!at)f.bytes[0]=~f.bytes[0];++f.writes;return true;}
    static bool verify(void *p,uint32_t n){auto &f=*(Flash *)p;++f.verifies;if(f.failVerify)return false;assert(n==f.expected.size());assert(f.bytes[0]==uint8_t(~uint8_t(f.expected[0])));f.bytes[0]=~f.bytes[0];assert(!memcmp(f.bytes.data(),f.expected.data(),n));return true;}
    static int commit(void *p){auto &f=*(Flash *)p;++f.commits;return f.unknown?-1:1;}
    static void close(void *p){++((Flash *)p)->closes;}
    static void reboot(void *p){++((Flash *)p)->reboots;}
    Ap01FirmwarePort port(){return {this,isBusy,begin,write,verify,commit,close,build,reboot};}
};
std::string readAll(const char *p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
std::string text(const String &s){return {s.c_str(),s.length()};}
Ap01HttpRequest request(const char *method,const char *path,const std::string &body,const char *token="0123456789abcdef0123456789abcdef"){
    Ap01HttpRequest r{};r.method=method;r.path=path;r.token=token;r.deviceToken=token;r.contentType="application/json";r.body=(const uint8_t *)body.data();r.length=body.size();return r;
}
std::string beginBody(const std::string &image,const char *id="fw-test",unsigned revision=0){
    uint32_t crc=0;for(unsigned i=0;i<4;++i)crc|=uint32_t(uint8_t(image[image.size()-4+i]))<<(8*i);char hex[9];snprintf(hex,9,"%08x",crc);
    std::string kind="third_party";
    if(image.size()>=0x675100&&!memcmp(image.data()+0x675000,"AP01APP1",8)) {
        unsigned type=uint8_t(image[0x6750fc]);if(type==1)kind="base";else if(type==2)kind="app_platform";
    }
    return "{\"device_mac\":\"AABBCCDDEEFF\",\"request_id\":\""+std::string(id)+"\",\"expected_revision\":"+std::to_string(revision)+",\"rom_kind\":\""+kind+"\",\"length\":"+std::to_string(image.size())+",\"recovery_crc\":\""+hex+"\"}";
}
const std::string commitBody="{\"device_mac\":\"AABBCCDDEEFF\",\"request_id\":\"fw-test\"}";
void upload(Ap01Firmware &fw,const std::string &image,size_t first=0){
    for(size_t at=first;at<image.size();at+=32768){auto offset=std::to_string(at);auto body=image.substr(at,32768);auto r=request("POST","/api/firmware/chunk",body);r.contentType="application/octet-stream";r.requestId="fw-test";r.offset=offset.c_str();assert(fw.handle(r,"bridge-test",3).status==200);}
}
struct Stream {std::string input,output;size_t at=0;};
int receive(void *p,uint8_t *out,size_t n,uint64_t){auto &s=*(Stream *)p;n=std::min(n,std::min<size_t>(2048,s.input.size()-s.at));memcpy(out,s.input.data()+s.at,n);s.at+=n;return n;}
int send(void *p,const uint8_t *out,size_t n,uint64_t){((Stream *)p)->output.append((const char *)out,n);return n;}
void unboundMaintenance(const std::string &folder,const std::string &image,Disk &disk,const Ap01VfsOps &ops) {
    struct Slots:Flash {
        int running=0,selected=0;unsigned selections=0;Ap01SlotImage identity;
        static int current(void *p){return ((Slots *)p)->running;}
        static bool inspect(void *p,unsigned,Ap01SlotImage &out){out=((Slots *)p)->identity;return true;}
        static int select(void *p,unsigned slot){auto &s=*(Slots *)p;++s.selections;s.selected=slot;return 1;}
        Ap01FirmwarePort callbacks(){auto result=port();result.runningSlot=current;result.inspectSlot=inspect;result.selectSlot=select;return result;}
    } fake;
    fake.expected=image;fake.identity.length=image.size();fake.identity.crc=1234;memcpy(fake.identity.build,fake.build,33);
    LittleFSClass fs(ops,folder.c_str());assert(fs.inspect("/bindings.bin")==0);
    Ap01MaintenancePort servicePort{&disk,fake.callbacks()};
    Ap01UpdateProgress progress;
    servicePort.firmware.progress=&progress;
    Ap01UpdateSnapshot screen;uint32_t seen=0;
    const char *filename="ap01-0055-app-platform-测试版.bin";
    servicePort.deviceCode=[](void *p,char out[9]){memcpy(out,((Disk *)p)->code,9);return 0;};
    {
        auto check=[](const Ap01HttpReply &reply,int status,const char *error){
            assert(reply.status==status&&strstr(reply.bytes.c_str(),error));
            assert(strstr(reply.bytes.c_str(),"\"device_mac\":\"AABBCCDDEEFF\""));
        };
        Ap01Maintenance auth(fs,servicePort,{},"AABBCCDDEEFF",28);assert(auth.begin());
        for(unsigned i=0;i<5;++i)check(auth.handle(request("GET","/api/app/status",{},"99999999"),1),401,"device_code");
        auto limited=auth.handle(request("GET","/api/app/status",{},disk.code),2);
        check(limited,429,"device_code_rate_limited");assert(strstr(limited.bytes.c_str(),"wait_30_seconds"));
        auto unavailable=servicePort;unavailable.deviceCode=nullptr;
        Ap01Maintenance noCode(fs,unavailable,{},"AABBCCDDEEFF",28);assert(noCode.begin());
        check(noCode.handle(request("GET","/api/app/status",{},disk.code),1),503,"device_code_unavailable");
        auto healthPort=servicePort;
        healthPort.appStatus=[](void *,Ap01SupervisorSnapshot &v){
            v.state=Ap01SupervisorState::Fault;v.fault=Ap01SupervisorFault::AppFailed;
            v.fault_health=-107;v.count=1;v.health[0]=-108;
        };
        Ap01Maintenance healthService(fs,healthPort,{},"AABBCCDDEEFF",28);assert(healthService.begin());
        auto healthReply=healthService.handle(request("GET","/api/maintenance/status",{},disk.code),1);
        assert(healthReply.status==200&&strstr(healthReply.bytes.c_str(),"\"fault_health\":-107")&&strstr(healthReply.bytes.c_str(),"\"health\":[-108]"));
        auto busyPort=servicePort;busyPort.enterOperation=[](void *){return false;};busyPort.leaveOperation=[](void *){};
        Ap01Maintenance busy(fs,busyPort,{},"AABBCCDDEEFF",28);assert(busy.begin());
        check(busy.handle(request("GET","/api/app/status",{},disk.code),1),409,"maintenance_busy");
    }

    {
        std::string stableFolder=folder+"/stable-policy";assert(!mkdir(stableFolder.c_str(),0700));
        LittleFSClass stableFs(ops,stableFolder.c_str());
        auto appPort=servicePort;
        appPort.diagnostic.runtime=[](void *){return Ap01RuntimeSnapshot{};};
        const std::string mark=R"({"device_mac":"AABBCCDDEEFF","request_id":"stable-policy","slot":0,"confirm":true})";
        Ap01Maintenance app(stableFs,appPort,{},"AABBCCDDEEFF",29);assert(app.begin());
        auto other=mark;other.replace(other.find("\"slot\":0"),8,"\"slot\":1");
        auto assigned=app.handle(request("POST","/api/firmware/stable",other,disk.code),1);
        assert(assigned.status==200&&strstr(assigned.bytes.c_str(),"\"stable_slot\":1"));
        Ap01Maintenance base(stableFs,servicePort,{},"AABBCCDDEEFF",29);assert(base.begin());
        assert(base.handle(request("POST","/api/firmware/stable",mark,"99999999"),1).status==401);
        auto baseMark=mark;baseMark.replace(baseMark.find("stable-policy"),13,"base-policy");
        auto applied=base.handle(request("POST","/api/firmware/stable",baseMark,disk.code),1);
        assert(applied.status==200&&strstr(applied.bytes.c_str(),"\"boot_safety\":\"stable_running\""));
        assert(!strstr(applied.bytes.c_str(),"stable_revision"));
        auto receipt=readAll((stableFolder+"/stable.bin").c_str());
        auto replay=base.handle(request("POST","/api/firmware/stable",baseMark,disk.code),2);
        assert(replay.status==200&&!strstr(replay.bytes.c_str(),"stable_revision"));
        assert(receipt==readAll((stableFolder+"/stable.bin").c_str()));
        auto nextMark=mark;nextMark.replace(nextMark.find("stable-policy"),strlen("stable-policy"),"stable-next");
        auto updated=base.handle(request("POST","/api/firmware/stable",nextMark,disk.code),3);
        assert(updated.status==200&&!strstr(updated.bytes.c_str(),"stable_revision"));
        Ap01Maintenance restarted(stableFs,servicePort,{},"AABBCCDDEEFF",31);assert(restarted.begin());
        auto stored=restarted.handle(request("GET","/api/firmware/slots",{},disk.code),2);
        assert(stored.status==200&&strstr(stored.bytes.c_str(),"\"stable_slot\":0")&&!strstr(stored.bytes.c_str(),"stable_revision"));
    }
    {
        Ap01Maintenance maintenance(fs,servicePort,{},"AABBCCDDEEFF",30);assert(maintenance.begin());
        Ap01HttpWorkspace workspace;
        assert(maintenance.handle(request("GET","/api/diagnostic/versions",{},""),1).status==401);
        auto versions=maintenance.handle(request("GET","/api/diagnostic/versions",{},disk.code),1);
        assert(versions.status==200 && strstr(versions.bytes.c_str(),"\"modified_version\":\"0.1.4\""));
        assert(strstr(versions.bytes.c_str(),"\"supports_app\":false") && strstr(versions.bytes.c_str(),"\"apps\":[]"));
        disk.denyLock=true;
        assert(maintenance.handle(request("GET","/health",{},disk.code),1).status==200);
        disk.denyLock=false;
        assert(maintenance.handle(request("GET","/api/firmware/slots",{},disk.code),1).status==200);
        assert(maintenance.handle(request("POST","/api/firmware/begin",beginBody(image),"99999999"),1).status==401&&!fake.opens);
        auto body=beginBody(image);body.pop_back();
        assert(maintenance.handle(request("POST","/api/firmware/begin",body+",\"filename\":\"/path/to/rom\"}",disk.code),1).status==400);
        body+=",\"filename\":\""+std::string(filename)+"\"}";
        auto begun=maintenance.handle(request("POST","/api/firmware/begin",body,disk.code),1);
        if(begun.status!=200)fprintf(stderr,"unbound begin: %d %s\n",begun.status,begun.bytes.c_str());
        assert(begun.status==200&&fake.opens==1);
        assert(progress.read(screen,seen)&&screen.phase==Ap01UpdatePhase::Uploading&&!strcmp(screen.name,filename));
        auto focus=screen.focus;
        auto first=image.substr(0,32768);
        Stream wire;wire.input="POST /api/firmware/chunk?request_id=fw-test&offset=0 HTTP/1.1\r\nAuthorization: Bearer 01234567\r\nContent-Type: application/octet-stream\r\nContent-Length: 32768\r\n\r\n"+first;
        assert(ap01ServeMaintenanceHttp(maintenance,{&wire,receive,send},2,5000,&workspace)&&wire.output.rfind("HTTP/1.1 200 ",0)==0);
        assert(progress.read(screen,seen)&&screen.focus==focus&&screen.received==32768&&screen.total==image.size());
        strcpy(disk.code,"76543210");
        auto chunk=request("POST","/api/firmware/chunk",first,"01234567");chunk.contentType="application/octet-stream";chunk.requestId="fw-test";chunk.offset="0";
        assert(maintenance.handle(chunk,3).status==401&&fake.writes==1);
        chunk.token=disk.code;assert(maintenance.handle(chunk,3).status==200&&fake.writes==1);
        for(size_t at=32768;at<image.size();at+=32768){
            auto offset=std::to_string(at),body=image.substr(at,32768);auto r=request("POST","/api/firmware/chunk",body,disk.code);
            r.contentType="application/octet-stream";r.requestId="fw-test";r.offset=offset.c_str();assert(maintenance.handle(r,4).status==200);
        }
        assert(maintenance.handle(request("POST","/api/firmware/commit",commitBody,disk.code),5).status==200);
        assert(maintenance.handle(request("POST","/api/firmware/commit",commitBody,disk.code),6).status==200&&fake.commits==1);
        auto receipt=maintenance.handle(request("GET","/api/firmware/fw-test",{},disk.code),6);
        assert(receipt.status==200&&!strstr(receipt.bytes.c_str(),"01234567")&&!strstr(receipt.bytes.c_str(),"76543210"));
        assert(maintenance.handle(request("GET","/api/firmware/fw-test",{},"0123456789abcdef0123456789abcdef"),6).status==401);
        assert(maintenance.handle(request("POST","/api/firmware/reboot",commitBody,disk.code),7).status==200);
        maintenance.afterResponse(true);assert(fake.reboots==1&&fs.inspect("/bindings.bin")==0);
        assert(progress.read(screen,seen)&&screen.phase==Ap01UpdatePhase::Rebooting&&!strcmp(screen.name,filename));
    }
    const char *hex="0123456789abcdef";
    for(unsigned i=0;i<16;++i){uint8_t b=image[0x675000+36+i];fake.build[2*i]=hex[b>>4];fake.build[2*i+1]=hex[b&15];}
    fake.running=1;
    {
        Ap01Maintenance maintenance(fs,servicePort,{},"AABBCCDDEEFF",31);assert(maintenance.begin());
        assert(maintenance.handle(request("GET","/api/firmware/fw-test",{},disk.code),10).status==200);
        assert(progress.read(screen,seen)&&screen.phase==Ap01UpdatePhase::Succeeded&&!strcmp(screen.name,filename));
        auto change=std::string("{\"device_mac\":\"AABBCCDDEEFF\",\"request_id\":\"local-switch\",\"target_slot\":0,\"expected_revision\":1,\"expected_image_crc\":1234}");
        assert(maintenance.handle(request("POST","/api/firmware/switch",change,"01234567"),11).status==401&&!fake.selections);
        assert(maintenance.handle(request("POST","/api/firmware/switch",change,disk.code),12).status==200&&fake.selected==0&&fake.selections==1);
        assert(maintenance.handle(request("POST","/api/firmware/switch",change,disk.code),13).status==200&&fake.selections==1);
        assert(fs.inspect("/bindings.bin")==0);
    }
    puts("unbound maintenance: menu-code HTTP OTA, rotation/replay, reboot receipt/restart and no-stable slot switch passed; no binding created");
}

// Boot/slot transitions use new logger instances over the same filesystem.
static void networkLogRecovery(const std::string &root,Disk &disk,Ap01VfsOps ops) {
    const std::string folder=root+"/log";
    assert(!mkdir(folder.c_str(),0700));
    LittleFSClass fs(ops,folder.c_str());
    constexpr char build[]="0123456789abcdef0123456789abcdef";
    Ap01NetworkLog first;
    first.note(0,Ap01NetEvent::CloseBusy,0,100);
    first.note(0,Ap01NetEvent::Close,-19,110);
    first.note(1,Ap01NetEvent::Accept,0,120);
    first.tick(fs,111,1,build,150,0);
    const std::string bank0=folder+"/netlog.0";
    auto original=readAll(bank0.c_str());
    assert(original.size()==Ap01NetworkLog::bytes);
    // Simulate power loss during the second record.
    {std::ofstream tail(bank0,std::ios::binary|std::ios::app);tail.write("ANL1",4);}
    Ap01NetworkLog second;
    second.tick(fs,222,0,build,7,1795600000);
    uint32_t seq,errors,lost;second.status(seq,errors,lost);
    assert(seq==2&&!errors&&!lost&&readAll(bank0.c_str())==original+"ANL1");
    // Bind the real authenticated maintenance router to the temporary disk.
    Ap01MaintenancePort port{};
    port.deviceCode=[](void *,char out[9]) {memcpy(out,"01234567",9);return 0;};
    port.diagnostic.context=(void *)bank0.c_str();
    port.diagnostic.file=[](void *context,const char *path,uint32_t at,uint8_t *out,unsigned n,uint32_t *total){
        if(strcmp(path,"/resource/ap01-diag/netlog.0"))return -2;
        auto data=readAll(static_cast<const char *>(context));*total=data.size();
        if(at>*total)return -22;
        unsigned count=std::min(n,*total-at);memcpy(out,data.data()+at,count);return int(count);
    };
    Ap01Maintenance service(fs,port,{},"AABBCCDDEEFF",222);assert(service.begin());
    const std::string body=R"({"device_mac":"AABBCCDDEEFF","path":"/resource/ap01-diag/netlog.0","offset":0,"length":192})";
    assert(service.handle(request("POST","/api/diagnostic/file",body,"wrong"),100).status==401);
    auto reply=service.handle(request("POST","/api/diagnostic/file",body,disk.code),101);
    std::string hex;
    for(unsigned char c:original){const char *digits="0123456789abcdef";hex+=digits[c>>4];hex+=digits[c&15];}
    assert(reply.status==200&&text(reply.bytes).find(hex)!=std::string::npos);
    // Check write failure and low-space refusal without damaging the previous bank.
    disk.failSave=true;
    second.note(1,Ap01NetEvent::Poll,-5,30000);
    second.tick(fs,222,0,build,30007,0);
    second.status(seq,errors,lost);assert(seq==2&&errors==1);
    disk.failSave=false;
    auto small=ops;
    small.statfs=[](void *,const char *,uint64_t *total,uint64_t *used){*total=0x140000;*used=*total-4096;return 0;};
    LittleFSClass lowSpace(small,folder.c_str());
    second.tick(lowSpace,222,0,build,60007,0);
    second.status(seq,errors,lost);assert(seq==2&&errors==2);
    for(unsigned i=1;i<=400;++i)second.tick(fs,222,0,build,60007+300000ull*i,0);
    second.status(seq,errors,lost);assert(seq==402&&errors==2);
    for(unsigned i=0;i<3;++i){
        auto file=fs.open(("/netlog."+std::to_string(i)).c_str(),"r");
        assert(file&&file.size()<=Ap01NetworkLog::bytes*Ap01NetworkLog::recordsPerFile);
    }
    Ap01NetworkLog reboot;reboot.tick(fs,333,1,build,8,0);
    reboot.status(seq,errors,lost);assert(seq==403&&!errors);
    puts("network log: previous boot authenticated export, torn write, rotation and space failure passed");
}

int main(int argc,char **argv){
    assert(argc==3);std::string root=argv[1],image=readAll(argv[2]);assert(image.size()>=6769704);
    Disk disk;Ap01VfsOps ops{&disk,prepare,openFile,closeFile,readFile,writeFile,seekFile,sizeFile,exists,mkdirFile,removeFile,renameFile,capacity};
    // The preceding application smoke test created this controlled binding.
    networkLogRecovery(root,disk,ops);
    Flash flash;flash.expected=image;
    unboundMaintenance(root+"/f21",image,disk,ops);
#ifndef AP01_MAINTENANCE_ONLY_TEST
    {
        LittleFSClass fs(ops,root.c_str());Ap01Business business(fs,{nullptr,present},9);assert(business.begin(0));
        Ap01Application app(fs,business,{&disk,randomBytes,lock,unlock,systemBusy},"AABBCCDDEEFF",9);assert(app.begin());
        AttachedMaintenance maintenance(fs,{&disk,flash.port()},app,9,disk);assert(maintenance.begin());app.businessOnline(true);
        auto start=beginBody(image);
        assert(maintenance.handle(request("POST","/api/firmware/begin",start,""),1).status==503);assert(!flash.opens);
        // No menu-code loader: diagnostics fails closed; firmware remains usable.
        assert(maintenance.handle(request("GET","/api/diagnostic/status",{},""),1).status==503);
        assert(maintenance.handle(request("GET","/api/diagnostic/status",{}),1).status==503);
        auto bad=start;bad.replace(bad.find("AABBCCDDEEFF"),12,"112233445566");assert(maintenance.handle(request("POST","/api/firmware/begin",bad),1).status==400);assert(!flash.opens);
        flash.busy=true;assert(maintenance.handle(request("POST","/api/firmware/begin",start),1).status==409);flash.busy=false;
        disk.loseRename=true;auto begin=maintenance.handle(request("POST","/api/firmware/begin",start),1);assert(begin.status==200&&flash.opens==1);
        assert(maintenance.handle(request("POST","/api/firmware/begin",start),2).status==200&&flash.opens==1);
        auto health=maintenance.handle(request("GET","/health",{}),2);assert(text(health.bytes).find("\"business_online\":false")!=std::string::npos);
        auto offline=app.businessHttp(request("POST","/api/status",{}),2);assert(offline.status==503&&text(offline.bytes).find("rejected")!=std::string::npos);
        auto first=image.substr(0,32768);
        Stream stream;stream.input="POST /api/firmware/chunk?request_id=fw-test&offset=0 HTTP/1.1\r\nAuthorization: Bearer 0123456789abcdef0123456789abcdef\r\nContent-Type: application/octet-stream\r\nContent-Length: 32768\r\n\r\n"+first;
        assert(ap01ServeMaintenanceHttp(maintenance,{&stream,receive,send},2,5000));assert(stream.output.rfind("HTTP/1.1 200 ",0)==0&&flash.writes==1);
        auto chunk=request("POST","/api/firmware/chunk",first);chunk.contentType="application/octet-stream";chunk.requestId="fw-test";chunk.offset="0";
        assert(maintenance.handle(chunk,3).status==200&&flash.writes==1);
        first[100]^=1;chunk.body=(const uint8_t *)first.data();assert(maintenance.handle(chunk,3).status==409&&flash.writes==1);
        assert(maintenance.handle(request("POST","/api/firmware/commit",commitBody),3).status==409&&!flash.verifies);
        for(size_t at=32768;at<image.size();at+=32768){auto offset=std::to_string(at),body=image.substr(at,32768);auto r=request("POST","/api/firmware/chunk",body);r.contentType="application/octet-stream";r.requestId="fw-test";r.offset=offset.c_str();assert(maintenance.handle(r,4).status==200);}
        auto result=maintenance.handle(request("POST","/api/firmware/commit",commitBody),5);assert(result.status==200&&text(result.bytes).find("\"result\":\"applied\"")!=std::string::npos);
        assert(flash.commits==1&&flash.verifies==1&&flash.closes==1);
        assert(maintenance.handle(request("POST","/api/firmware/commit",commitBody),6).status==200&&flash.commits==1);
        assert(maintenance.handle(request("POST","/api/firmware/reboot",commitBody),7).status==200);maintenance.afterResponse(false);assert(!flash.reboots);
        assert(maintenance.handle(request("POST","/api/firmware/reboot",commitBody),8).status==200);assert(!flash.reboots);maintenance.afterResponse(true);assert(flash.reboots==1);
    }
    const char *digits="0123456789abcdef";for(unsigned i=0;i<16;++i){uint8_t b=image[0x675000+36+i];flash.build[2*i]=digits[b>>4];flash.build[2*i+1]=digits[b&15];}
    {
        LittleFSClass fs(ops,root.c_str());Ap01Business business(fs,{nullptr,present},10);assert(business.begin(0));
        Ap01Application app(fs,business,{&disk,randomBytes,lock,unlock,systemBusy},"AABBCCDDEEFF",10);assert(app.begin());
        AttachedMaintenance maintenance(fs,{&disk,flash.port()},app,10,disk);assert(maintenance.begin());app.businessOnline(true);
        auto query=maintenance.handle(request("GET","/api/firmware/fw-test",{}),10);assert(query.status==200&&text(query.bytes).find("\"boot_confirmed\":true")!=std::string::npos);
        assert(maintenance.handle(request("POST","/api/firmware/reboot",commitBody),11).status==200);maintenance.afterResponse(true);assert(flash.reboots==1);
        auto health=maintenance.handle(request("GET","/health",{}),12);assert(text(health.bytes).find("\"business_online\":true")!=std::string::npos);
    }
    for(unsigned scenario=0;scenario<4;++scenario){
        std::string folder=root+"/f"+std::to_string(scenario);LittleFSClass fs(ops,folder.c_str());Flash fake;fake.expected=image;
        {
            Ap01Firmware fw(fs,fake.port(),"AABBCCDDEEFF");assert(fw.begin());auto body=beginBody(image);
            if(scenario==3){disk.failSave=true;assert(fw.handle(request("POST","/api/firmware/begin",body),"bridge-test",1).status==503);disk.failSave=false;assert(!fake.opens);continue;}
            assert(fw.handle(request("POST","/api/firmware/begin",body),"bridge-test",1).status==200);
            if(scenario==0){auto first=image.substr(0,1024);auto r=request("POST","/api/firmware/chunk",first);r.contentType="application/octet-stream";r.requestId="fw-test";r.offset="0";assert(fw.handle(r,"bridge-test",2).status==200);}
            else {
                upload(fw,image);fake.failVerify=scenario==1;fake.unknown=scenario==2;
                auto result=fw.handle(request("POST","/api/firmware/commit",commitBody),"bridge-test",5);
                assert(result.status==(scenario==1?500:503));assert(fake.commits==(scenario==2?1u:0u));
                if(scenario==2){assert(fw.blocksBusiness());assert(fw.handle(request("POST","/api/firmware/commit",commitBody),"bridge-test",6).status==503&&fake.commits==1);auto next=beginBody(image,"next",1);assert(fw.handle(request("POST","/api/firmware/begin",next),"bridge-test",7).status==409);}
            }
        }
        Ap01Firmware restored(fs,fake.port(),"AABBCCDDEEFF");assert(restored.begin());
        auto reply=restored.handle(request("GET","/api/firmware/fw-test",{}),"bridge-test",20);
        if(scenario==0)assert(reply.status==200&&text(reply.bytes).find("interrupted_before_commit")!=std::string::npos&&!restored.blocksBusiness());
        if(scenario==2)assert(reply.status==503&&restored.blocksBusiness());
    }
    {
        std::string folder=root+"/f4";LittleFSClass fs(ops,folder.c_str());Flash fake;
        {File f=fs.open("/firmware.bin","w");const uint8_t bad[12]={'A','P','F','2',255,255,255,255,0,0,0,0};assert(f.write(bad,12)==12);}
        Ap01Firmware fw(fs,fake.port(),"AABBCCDDEEFF");assert(!fw.begin()&&fw.blocksBusiness());assert(fw.handle(request("GET","/api/firmware/status",{}),"bridge-test",1).status==503);assert(!fake.opens);
    }
    {
        std::string folder=root+"/f5";LittleFSClass fs(ops,folder.c_str());Flash fake;
        Ap01Firmware fw(fs,fake.port(),"AABBCCDDEEFF");assert(fw.begin());
        auto body=beginBody(image);assert(fw.handle(request("POST","/api/firmware/begin",body),"bridge-test",1).status==200);
        fw.tick(300001);assert(!fw.blocksBusiness()&&fake.closes==1);
        auto result=fw.handle(request("GET","/api/firmware/fw-test",{}),"bridge-test",300002);
        assert(result.status==200&&text(result.bytes).find("receive_timeout")!=std::string::npos);
    }
    {
        std::string folder=root+"/f6";LittleFSClass fs(ops,folder.c_str());Flash fake;
        auto binding=readAll((root+"/bindings.bin").c_str());std::ofstream(folder+"/bindings.bin",std::ios::binary).write(binding.data(),binding.size());
        std::ofstream(folder+"/bundle/state.bin",std::ios::binary)<<"BAD";
        Ap01Business business(fs,{nullptr,present},11);assert(!business.begin(0));
        Ap01Application app(fs,business,{&disk,randomBytes,lock,unlock,systemBusy},"AABBCCDDEEFF",11);assert(app.begin());app.businessOnline(true);
        CompactFrameHeader header;header.op=1;header.requestNo=1;header.payloadLen=2;header.session[0]=1;
        uint8_t raw[48];assert(compactFrameEncode(header,raw));std::string body((char *)raw,48);body+="{}";
        auto status=request("POST","/api/status",body);status.contentType="application/vnd.codex-status.frame";
        auto reply=app.businessHttp(status,1);assert(reply.status==200&&reply.frame);
        assert(text(reply.bytes).find("publish_complete_bundle")!=std::string::npos&&text(reply.bytes).find("\"bundle_state\":\"recovery\"")!=std::string::npos);
    }
    {
        struct Slots:Flash {
            int running=0,selected=0;unsigned selections=0;bool valid=true,healthy=true;
            Ap01SlotImage identity;
            static int current(void *p){return ((Slots *)p)->running;}
            static bool health(void *p){return ((Slots *)p)->healthy;}
            static bool inspect(void *p,unsigned slot,Ap01SlotImage &out){auto &s=*(Slots *)p;if(!s.valid||slot>1)return false;out=s.identity;return true;}
            static int select(void *p,unsigned slot){auto &s=*(Slots *)p;++s.selections;s.selected=slot;return s.unknown?-1:1;}
            Ap01FirmwarePort callbacks(){auto result=port();result.runningSlot=current;result.inspectSlot=inspect;result.selectSlot=select;return result;}
        } fake;
        fake.identity.length=image.size();fake.identity.crc=1234;memcpy(fake.identity.build,fake.build,33);
        std::string folder=root+"/f7";LittleFSClass fs(ops,folder.c_str());
        auto binding=readAll((root+"/bindings.bin").c_str());std::ofstream(folder+"/bindings.bin",std::ios::binary).write(binding.data(),binding.size());
        const std::string mark="{\"device_mac\":\"AABBCCDDEEFF\",\"request_id\":\"stable-test\",\"slot\":0,\"confirm\":true}";
        const std::string change="{\"device_mac\":\"AABBCCDDEEFF\",\"request_id\":\"switch-test\",\"target_slot\":0,\"expected_revision\":0,\"expected_image_crc\":1234}";
        const std::string reboot="{\"device_mac\":\"AABBCCDDEEFF\",\"request_id\":\"switch-test\"}";
        {
            // Business never starts: maintenance still authenticates and works.
            Ap01Business business(fs,{nullptr,present},20);
            Ap01Application app(fs,business,{&disk,randomBytes,lock,unlock,systemBusy},"AABBCCDDEEFF",20);assert(app.begin());
        AttachedMaintenance maintenance(fs,{&disk,fake.callbacks()},app,20,disk);assert(maintenance.begin());
            assert(maintenance.handle(request("POST","/api/firmware/switch",change,""),1).status==503);
            assert(maintenance.handle(request("POST","/api/firmware/stable",mark),1).status==200);
            assert(maintenance.handle(request("POST","/api/firmware/stable",mark),2).status==200);
            assert(maintenance.handle(request("POST","/api/firmware/switch",change),2).status==409&&!fake.selections);
        }
        fake.running=1;
        {
            Ap01Business business(fs,{nullptr,present},21);
            Ap01Application app(fs,business,{&disk,randomBytes,lock,unlock,systemBusy},"AABBCCDDEEFF",21);assert(app.begin());
        AttachedMaintenance maintenance(fs,{&disk,fake.callbacks()},app,21,disk);assert(maintenance.begin());
            fake.valid=false;assert(maintenance.handle(request("POST","/api/firmware/switch",change),3).status==409&&!fake.selections);fake.valid=true;
            fake.identity.crc++;assert(maintenance.handle(request("POST","/api/firmware/switch",change),3).status==409&&!fake.selections);fake.identity.crc--;
            auto reply=maintenance.handle(request("POST","/api/firmware/switch",change),4);
            assert(reply.status==200&&fake.selections==1&&fake.selected==0&&!fake.writes&&!fake.opens);
            assert(maintenance.handle(request("POST","/api/firmware/switch",change),5).status==200&&fake.selections==1);
            assert(maintenance.handle(request("POST","/api/firmware/reboot",reboot),6).status==200);maintenance.afterResponse(false);assert(!fake.reboots);
            assert(maintenance.handle(request("POST","/api/firmware/reboot",reboot),7).status==200);maintenance.afterResponse(true);assert(fake.reboots==1);
        }
        fake.running=0;
        {
            Ap01Business business(fs,{nullptr,present},22);
            Ap01Application app(fs,business,{&disk,randomBytes,lock,unlock,systemBusy},"AABBCCDDEEFF",22);assert(app.begin());
        AttachedMaintenance maintenance(fs,{&disk,fake.callbacks()},app,22,disk);assert(maintenance.begin());
            auto reply=maintenance.handle(request("GET","/api/firmware/switch-test",{}),8);
            assert(reply.status==200&&text(reply.bytes).find("\"boot_confirmed\":true")!=std::string::npos);
            assert(maintenance.handle(request("POST","/api/firmware/switch",change),9).status==200&&fake.selections==1);
            assert(maintenance.handle(request("POST","/api/firmware/reboot",reboot),10).status==200);maintenance.afterResponse(true);assert(fake.reboots==1);
        }
        {
            // A lost switch result must not cause a second partition commit.
            std::string unknownFolder=root+"/f8";LittleFSClass unknownFs(ops,unknownFolder.c_str());
            auto stableBytes=readAll((folder+"/stable.bin").c_str());
            std::ofstream(unknownFolder+"/stable.bin",std::ios::binary).write(stableBytes.data(),stableBytes.size());
            fake.running=1;fake.unknown=true;unsigned before=fake.selections;
            {
                Ap01Firmware fw(unknownFs,fake.callbacks(),"AABBCCDDEEFF");assert(fw.begin());
                assert(fw.handle(request("POST","/api/firmware/switch",change),"bridge-test",1).status==503);
                assert(fw.handle(request("POST","/api/firmware/switch",change),"bridge-test",2).status==503&&fake.selections==before+1);
                assert(fw.blocksBusiness());
            }
            fake.running=0;fake.unknown=false;
            Ap01Firmware restored(unknownFs,fake.callbacks(),"AABBCCDDEEFF");assert(restored.begin()&&!restored.blocksBusiness());
            auto receipt=restored.handle(request("GET","/api/firmware/switch-test",{}),"bridge-test",3);
            assert(receipt.status==200&&text(receipt.bytes).find("\"boot_confirmed\":true")!=std::string::npos);
        }
        {
            std::string badFolder=root+"/f9";LittleFSClass badFs(ops,badFolder.c_str());
            std::ofstream(badFolder+"/stable.bin",std::ios::binary)<<"APS9-corrupt";
            Ap01Firmware fw(badFs,fake.callbacks(),"AABBCCDDEEFF");assert(fw.begin());
            auto reply=fw.handle(request("GET","/api/firmware/slots",{}),"bridge-test",1);
            assert(text(reply.bytes).find("stable_storage_unavailable")!=std::string::npos);
            assert(fw.handle(request("POST","/api/firmware/begin",beginBody(image)),"bridge-test",1).status==200);
            assert(fw.handle(request("DELETE","/api/firmware/fw-test",{}),"bridge-test",2).status==200);
            const std::string manual="{\"device_mac\":\"AABBCCDDEEFF\",\"request_id\":\"rescue-no-stable\",\"target_slot\":1,\"expected_revision\":1}";
            assert(fw.handle(request("POST","/api/firmware/switch",manual),"bridge-test",3).status==200);
            fake.opens=0;fake.writes=0;
        }
        {
            std::string rescuedFolder=root+"/f20";LittleFSClass rescuedFs(ops,rescuedFolder.c_str());
            auto receipt=readAll((folder+"/firmware.bin").c_str());
            std::ofstream(rescuedFolder+"/firmware.bin",std::ios::binary).write(receipt.data(),receipt.size());
            fake.running=1;
            Ap01Firmware rescued(rescuedFs,fake.callbacks(),"AABBCCDDEEFF");assert(rescued.begin()&&!rescued.blocksBusiness());
            auto result=rescued.handle(request("GET","/api/firmware/status",{}),"bridge-test",1);
            assert(text(result.bytes).find("booted_other_slot")!=std::string::npos);
        }
        for(unsigned scenario=0;scenario<8;++scenario) {
            std::string trialFolder=root+"/f"+std::to_string(10+scenario);LittleFSClass trialFs(ops,trialFolder.c_str());
            auto stableBytes=readAll((folder+"/stable.bin").c_str());
            if(scenario!=7)std::ofstream(trialFolder+"/stable.bin",std::ios::binary).write(stableBytes.data(),stableBytes.size());
            auto receipt=readAll((folder+"/firmware.bin").c_str());
            std::string body(receipt.data()+12,receipt.size()-12);auto at=body.find("\"target_slot\":0");assert(at!=std::string::npos);body[at+14]='1';
            uint8_t header[12]={'A','P','F','1'};put32(header+4,body.size());put32(header+8,v2Crc32((const uint8_t *)body.data(),body.size()));
            {std::ofstream file(trialFolder+"/firmware.bin",std::ios::binary);file.write((char *)header,12);file<<body;}
            fake.running=fake.selected=1;fake.unknown=scenario==3;fake.valid=scenario!=4;fake.healthy=true;
            unsigned before=fake.selections;auto callbacks=fake.callbacks();callbacks.bootHealthy=Slots::health;
            {
                Ap01Firmware fw(trialFs,callbacks,"AABBCCDDEEFF");assert(fw.begin(100));
                auto status=[&](uint64_t now){return text(fw.handle(request("GET","/api/firmware/switch-test",{}),"bridge-test",now).bytes);};
                if(scenario==7){assert(status(101).find("unconfigured")!=std::string::npos&&fake.selections==before);continue;}
                if(scenario==3){assert(status(101).find("\"boot_safety\":\"unknown\"")!=std::string::npos);fw.tick(10000);assert(fake.selections==before+(scenario==3));continue;}
                assert(fake.selected==0&&fake.selections==before+1&&!fw.blocksBusiness());
                assert(status(101).find("\"result\":\"trial\"")!=std::string::npos);
                if(scenario==1||scenario==6) {
                    fake.healthy=false;fw.tick(10000);fw.tick(60100);
                    assert(fake.selected==0&&fake.selections==before+1&&status(30101).find("retained_stable")!=std::string::npos);
                } else if(scenario==5) {
                    std::string manual=change;auto revision=manual.find("\"expected_revision\":0");manual[revision+20]='1';
                    manual.replace(manual.find("switch-test"),11,"rescue-test");
                    assert(fw.handle(request("POST","/api/firmware/switch",manual),"bridge-test",103).status==200);
                    fw.tick(15000);auto slots=text(fw.handle(request("GET","/api/firmware/slots",{}),"bridge-test",15001).bytes);
                    assert(fake.selected==0&&slots.find("retained_stable")!=std::string::npos);
                } else {
                    if(scenario==2){fw.tick(9100);fake.healthy=false;fw.tick(9101);fake.healthy=true;fw.tick(9200);fw.tick(39199);assert(fake.selected==0);fw.tick(39200);}
                    else {fw.tick(30100);assert(fake.selected==0);fw.tick(30101);}
                    assert(fake.selected==1&&fake.selections==before+2&&status(40000).find("healthy_locked")!=std::string::npos);
                }
            }
            // Persisted trial remains Failed for the older stable service.
            if(scenario!=5) {
                fake.running=0;fake.unknown=false;fake.valid=true;
                Ap01Firmware fallback(trialFs,fake.callbacks(),"AABBCCDDEEFF");assert(fallback.begin()&&!fallback.blocksBusiness());
                auto result=text(fallback.handle(request("GET","/api/firmware/switch-test",{}),"bridge-test",1).bytes);
                assert(result.find("\"result\":\"rejected\"")!=std::string::npos&&result.find("boot_trial_pending")!=std::string::npos);
            }
        }
    }
    for(unsigned scenario=0;scenario<2;++scenario) {
        std::string opaque=scenario?std::string(296,'\0'):image;
        if(!scenario)memset(&opaque[0x675000],0,52); // No proprietary App manifest.
        opaque[0x10]^=0x5a;opaque[0xb0]^=0x33; // Different board config and entry.
        memcpy(&opaque[opaque.size()-40],"0x5245434f56455259544147",24);
        for(unsigned i=0;i<4;++i)opaque[opaque.size()-8+i]=char(opaque.size()>>(8*(3-i)));
        put32((uint8_t *)&opaque[252],v2Crc32((const uint8_t *)opaque.data(),252));
        uint32_t crc=0;for(size_t i=0;i<opaque.size()-4;++i){crc^=uint8_t(opaque[i]);for(unsigned j=0;j<8;++j)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));}
        put32((uint8_t *)&opaque[opaque.size()-4],crc);
        Flash fake;fake.expected=opaque;std::string folder=root+"/f"+std::to_string(18+scenario);LittleFSClass fs(ops,folder.c_str());
        Ap01Firmware fw(fs,fake.port(),"AABBCCDDEEFF");assert(fw.begin());
        assert(fw.handle(request("POST","/api/firmware/begin",beginBody(opaque)),"bridge-test",1).status==200);
        for(size_t at=0;at<opaque.size();at+=32768) {
            auto offset=std::to_string(at),body=opaque.substr(at,32768);auto r=request("POST","/api/firmware/chunk",body);
            r.contentType="application/octet-stream";r.requestId="fw-test";r.offset=offset.c_str();
            assert(fw.handle(r,"bridge-test",2).status==200);
        }
        assert(fw.handle(request("POST","/api/firmware/commit",commitBody),"bridge-test",3).status==200&&fake.commits==1);
    }
    puts("firmware: authenticated OTA, replay/conflict, revision fences, readback, unknown/storage failures, explicit slot selection/recovery, 9s health/30s timeout/fault cases; opaque board/entry, no App manifest and minimal integrity-valid image accepted");
#endif
    return 0;
}
