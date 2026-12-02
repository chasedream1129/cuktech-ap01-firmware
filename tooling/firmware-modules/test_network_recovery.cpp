#include "app_network.h"
#include "network_log.h"
#include "test_app_file_store.h"
#include <cassert>
#include <cstdio>
#include <future>
#include <thread>

namespace {
// Hold the real adapter guard inside UDP receive until TCP has tried listen.
struct DiscoveryRace {
    std::promise<void> holding,release,done;
    unsigned tcpCalls=0,yields=0,lockFailures=0;
    bool releaseOnYield=true;
    int tcpResult=2;
    static int listen(void *p,uint16_t,bool udp) {
        auto &b=*static_cast<DiscoveryRace *>(p);
        if(udp)return 1;
        ++b.tcpCalls;return b.tcpResult;
    }
    static int receive(void *p,int,uint8_t *,uint32_t,Ap01Peer *) {
        auto &b=*static_cast<DiscoveryRace *>(p);
        b.holding.set_value();b.release.get_future().wait();return AP01_NET_AGAIN;
    }
    static void event(void *p,Ap01NetEvent stage,int value) {
        if(stage==Ap01NetEvent::TcpListenLock){
            assert(value==-16);++static_cast<DiscoveryRace *>(p)->lockFailures;
        }
    }
    static bool clock(void *p,uint64_t *t) {*t=static_cast<DiscoveryRace *>(p)->yields;return true;}
    static bool pause(void *p) {
        auto &b=*static_cast<DiscoveryRace *>(p);
        if(++b.yields==1&&b.releaseOnYield){b.release.set_value();b.done.get_future().wait();}
        return true;
    }
};
void discoveryRace(bool releaseOnYield) {
    DiscoveryRace b;b.releaseOnYield=releaseOnYield;
    Ap01AppNetwork network({&b,DiscoveryRace::listen,nullptr,[](void *,int){return 0;},nullptr,DiscoveryRace::receive},
                           &b,DiscoveryRace::clock,DiscoveryRace::pause,18081,8767,DiscoveryRace::event);
    auto api=network.table();int udp=api.listen(api.context,8767,1);assert(udp>0);
    std::thread discovery([&]{
        uint8_t byte;Ap01Peer peer{};api.receive_from(api.context,udp,&byte,1,&peer);
        b.done.set_value();
    });
    b.holding.get_future().wait();
    int tcp=api.listen(api.context,18081,0);
    if(!b.yields||!releaseOnYield)b.release.set_value();
    discovery.join();
    std::printf("UDP holding guard: tcp=%d backend_calls=%u yields=%u\n",tcp,b.tcpCalls,b.yields);
    std::fflush(stdout);
    if(releaseOnYield)assert(tcp>0&&b.tcpCalls==1&&b.yields==1);
    else assert(tcp<0&&!b.tcpCalls&&b.yields>0&&b.yields<=1000);
    assert(b.lockFailures==(releaseOnYield?0u:1u));
    unsigned yields=b.yields,calls=b.tcpCalls;
    b.tcpResult=-98;
    assert(api.listen(api.context,18081,0)<0&&b.tcpCalls==calls+1&&b.yields==yields);
}
struct Backend {
    Ap01NetworkOps calls{};
    Ap01NetworkLog log;
    uint32_t ms=0;
    bool used[8]{};
    unsigned closes[8]{};
    unsigned busy=0,success=0,failed=0,accepted=0;
    int occupancy=0,listenState=-1;
    int closing=0;
    bool fail=false;
    int closeResult=0;
    static int allocate(Backend &b) {
        for(int fd=0;fd<8;++fd)if(!b.used[fd]){b.used[fd]=true;return fd;}
        return -1;
    }
    static void event(void *p,Ap01NetEvent event,int value) {
        auto &b=*(Backend *)p;
        b.log.note(0,event,value,++b.ms);
        switch(event){
        case Ap01NetEvent::CloseBusy:++b.busy;break;
        case Ap01NetEvent::Close:
            if(value){assert(value==-19);++b.failed;}
            else ++b.success;
            break;
        case Ap01NetEvent::Occupancy:b.occupancy=value;break;
        case Ap01NetEvent::Listen:b.listenState=value;break;
        case Ap01NetEvent::Accept:if(!value)++b.accepted;break;
        default:break;
        }
    }
    static int listen(void *p,uint16_t,bool){return allocate(*(Backend *)p);}
    static int accept(void *p,int){return allocate(*(Backend *)p);}
    static int poll(void *,int,unsigned){return 1;}
    static int close(void *p,int fd) {
        auto &b=*(Backend *)p;assert(b.used[fd]);b.used[fd]=false;++b.closes[fd];
        return b.fail?-19:0;
    }
    static int receive(void *p,int fd,uint8_t *,uint32_t,Ap01Peer *peer) {
        auto &b=*(Backend *)p;assert(fd==1&&b.used[fd]);
        // This synchronous callback holds the same guard as a UDP worker.
        b.closeResult=b.calls.close(b.calls.context,b.closing);
        assert(b.used[2]);peer->port=18081;return 0;
    }
};
}

int main() {
    discoveryRace(true);discoveryRace(false);
    Backend b;
    Ap01AppNetwork network({&b,Backend::listen,Backend::accept,Backend::close,
                            Backend::poll,Backend::receive},&b,nullptr,nullptr,18081,18082,Backend::event);
    auto api=b.calls=network.table();
    int listener=api.listen(api.context,18081,0),udp=api.listen(api.context,18082,1);
    assert(listener>0&&udp>0&&b.listenState==0&&b.occupancy==2);
    char root[]="/tmp/ap01-network-recovery-XXXXXX";assert(mkdtemp(root));
    Disk disk;auto ops=disk.ops();
    ops.prepare=[](void *,const char *){return 0;};
    LittleFSClass files(ops,root);
    const char build[]="0123456789abcdef0123456789abcdef";
    b.log.note(0,Ap01NetEvent::Listen,-98,19);
    b.log.tick(files,101,0,build,20,0);
    for(unsigned i=0;i<64;++i) {
        int client=api.accept(api.context,listener);assert(client>0);
        b.closing=client;b.fail=i==0;uint8_t byte=0;Ap01Peer peer{};
        assert(!api.receive_from(api.context,udp,&byte,1,&peer));
        assert(b.closeResult==0&&!b.used[2]&&b.closes[2]==i+1);
        assert(api.close(api.context,client)==-1&&b.occupancy==2);
    }
    b.fail=false;
    assert(b.busy==64&&b.accepted==64&&b.success==63&&b.failed==1);
    for(unsigned i=0;i<6;++i)assert(api.accept(api.context,listener)>0);
    assert(api.accept(api.context,listener)==-1&&b.occupancy==8);
    network.retire();
    assert(api.close(api.context,udp)==-1&&api.close(api.context,listener)==-1);
    assert(api.listen(api.context,18081,0)==-1);
    for(bool used:b.used)assert(!used);
    assert(b.occupancy==0&&b.listenState==1&&b.success==71);
    assert(b.closes[0]==1&&b.closes[1]==1&&b.closes[2]==65);
    b.log.tick(files,101,0,build,30020,0);
    Ap01NetworkLog restarted;restarted.tick(files,102,1,build,10,0);
    File file=files.open("/netlog.0","r");
    uint8_t record[Ap01NetworkLog::bytes]{};
    auto word=[&](unsigned index) {
        const uint8_t *p=record+4*index;
        return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;
    };
    assert(file.read(record,sizeof(record))==sizeof(record));
    assert(word(17)==0&&word(22)==1&&word(25)==uint32_t(-98));
    assert(file.read(record,sizeof(record))==sizeof(record));
    assert(word(1)==2&&word(2)==101&&word(7)==0&&word(20)==64);
    assert(word(21)==71&&word(26)==0&&word(44)==1); // successful closes and final occupancy
    assert(file.read(record,sizeof(record))==sizeof(record));
    assert(word(1)==3&&word(2)==102&&word(7)==1);
    file.close();assert(files.remove("/netlog.0")&&!rmdir(root));
    std::puts("64 contended closes, uncertain close result, all 8 fds and slots reclaimed, counters durable across modeled reboot");
}
