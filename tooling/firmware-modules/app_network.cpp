#include "app_network.h"
#include <string.h>
#include <limits.h>
#if defined(__riscv)
static_assert(sizeof(Ap01Peer)==8&&sizeof(Ap01NetworkOps)==36,"RV32 direct network layout");
#endif
namespace {
// Internal BUSY is distinct from transport AGAIN; neither crosses the API.
constexpr int Busy=INT_MIN;
struct Deadline {
    uint64_t end,last;uint32_t attempts;
    bool (*clock)(void *,uint64_t *);bool (*yield)(void *);void *context;
    Deadline(uint64_t until,void *p,bool (*now)(void *,uint64_t *),bool (*pause)(void *))
        :end(until),last(0),attempts(0),clock(now),yield(pause),context(p){
        if(clock&&yield&&clock(context,&last)&&last<end)
            attempts=uint32_t(end-last>60000?60000:end-last);
    }
    bool retry(){
        if(!attempts||!yield(context))return false;
        --attempts;uint64_t now=0;
        if(!clock(context,&now)||now<last||now>=end)return false;
        last=now;return true;
    }
};
}
int32_t Ap01AppNetwork::publish(Slot &slot,int fd,unsigned kind) {
    int32_t handle=int32_t(nextHandle++);
    slot.fd=fd;slot.kind=kind;slot.handle.store(handle);
    observe(Ap01NetEvent::Occupancy,++occupied);
    if(kind==0&&++tcpListeners==1)observe(Ap01NetEvent::Listen,0);
    if(kind==1)observe(Ap01NetEvent::Accept,0);
    return handle;
}
int Ap01AppNetwork::reap(Slot &slot) {
    // A failed close may already have freed the fd in ROM. Drop the owned
    // number exactly once, even on failure, so reuse cannot cause a second close.
    int result=io.close(io.context,slot.fd);
    slot.fd=-1;slot.handle.store(0);
    observe(Ap01NetEvent::Close,result);
    observe(Ap01NetEvent::Occupancy,--occupied);
    if(slot.kind==0&&--tcpListeners==0)observe(Ap01NetEvent::Listen,1);
    return result;
}
void Ap01AppNetwork::unlock() {
    do {
        if(pending.exchange(0)){
            bool closeAll=retired.load();
            for(auto &slot:slots)
                if(closeAll?slot.fd>=0:slot.handle.load()<0)reap(slot);
        }
        lock.clear();
        // A close that lost the guard after the scan published pending before
        // trying the lock. Recheck after release so one side owns that handoff.
    }while(pending.load()&&!lock.test_and_set());
}
void Ap01AppNetwork::retire(){
    retired.store(true);
    pending.store(1);
    Guard g(this);
}
Ap01AppNetwork::Slot *Ap01AppNetwork::slot(int32_t handle){
    if(handle>0)for(auto &s:slots)if(s.handle.load()==handle)return &s;
    return nullptr;
}
int32_t Ap01AppNetwork::listen(void *p,uint16_t port,uint32_t udp){
    auto &s=*static_cast<Ap01AppNetwork *>(p);
    if(udp>1||!port||port!=(udp?s.udpPort:s.tcpPort)||(!s.io.listen&&!s.io.listenObserved)||!s.io.close)return -1;
    Guard g(p);
    if(!g.held) {
        // Discovery and business start independently. Wait only for the
        // adapter guard; never replay a socket, bind or listen operation.
        constexpr uint64_t lockWaitMs=1000;
        uint64_t start;
        if(s.clock&&s.clock(s.clockContext,&start)&&start<=UINT64_MAX-lockWaitMs) {
            Deadline budget(start+lockWaitMs,s.clockContext,s.clock,s.yield);
            while(!s.retired.load()&&budget.retry()) {
                g.held=!s.lock.test_and_set();
                if(g.held)break;
            }
        }
        if(!g.held&&!s.retired.load())
            s.observe(udp?Ap01NetEvent::UdpListenLock:Ap01NetEvent::TcpListenLock,-16);
    }
    if(!g||s.nextHandle>INT32_MAX)return -1;
    for(auto &slot:s.slots)if(!slot.handle.load()){
        int fd=s.io.listenObserved?s.io.listenObserved(port,udp!=0,s.clockContext,s.event):s.io.listen(s.io.context,port,udp!=0);
        if(fd<0){
            if(!s.io.listenObserved)s.error(Ap01NetEvent::Listen,fd);
            return -1;
        }
        return s.publish(slot,fd,udp?2u:0u);
    }
    s.observe(Ap01NetEvent::Listen,-28);return -1;
}
int32_t Ap01AppNetwork::accept(void *p,int32_t handle){
    Guard g(p);auto &s=g.self;
    if(!g||!s.io.accept||!s.io.poll||!s.io.close||s.nextHandle>INT32_MAX)return -1;
    auto *listener=s.slot(handle);if(!listener||listener->kind!=0)return -1;
    for(auto &slot:s.slots)if(!slot.handle.load()){
        int ready=s.io.poll(s.io.context,listener->fd,1);
        if(ready!=1){s.error(Ap01NetEvent::Poll,ready);return -1;}
        int fd=s.io.accept(s.io.context,listener->fd);
        if(fd<0){s.error(Ap01NetEvent::Accept,fd);return -1;}
        return s.publish(slot,fd,1);
    }
    s.observe(Ap01NetEvent::Accept,-28);return -1;
}
int32_t Ap01AppNetwork::close(void *p,int32_t handle){
    auto &s=*(Ap01AppNetwork *)p;
    if(handle<=0)return -1;
    // A handle is never reused during this adapter's lifetime. The CAS both
    // checks identity and invalidates it for new operations without the guard.
    for(auto &slot:s.slots) {
        int32_t expected=handle;
        if(!slot.handle.compare_exchange_strong(expected,-handle))continue;
        s.pending.store(1);
        Guard g(p);
        if(!g.held){s.observe(Ap01NetEvent::CloseBusy,1);return 0;}
        if(slot.handle.load()!=-handle)return 0; // A previous guard already reaped it.
        return s.reap(slot)?-1:0;
    }
    return -1;
}
int32_t Ap01AppNetwork::wait(void *p,int32_t handle,uint32_t events,uint64_t deadline){
    auto &s=*(Ap01AppNetwork *)p;
    if(!events||(events&~5u)||!s.io.poll)return -1;
    Deadline budget(deadline,s.clockContext,s.clock,s.yield);if(!budget.attempts)return 0;
    do {
        {Guard g(p);if(g){
            auto *slot=s.slot(handle);if(!slot)return -1;
            int n=s.io.poll(s.io.context,slot->fd,events);
            if(n<0){s.error(Ap01NetEvent::Poll,n);return -1;}
            if(n)return (uint32_t(n)&~events)?-1:n;
        }else if(g.held)return -1;}
    }while(budget.retry());
    return 0;
}
int32_t Ap01AppNetwork::receive(void *p,int32_t handle,uint8_t *out,uint32_t n,uint64_t deadline){
    auto &s=*(Ap01AppNetwork *)p;if(!out||!n||n>INT32_MAX||!s.io.receive)return -1;
    Deadline budget(deadline,s.clockContext,s.clock,s.yield);if(!budget.attempts)return -1;
    do {
        int got=Busy;
        {Guard g(p);if(g){auto *slot=s.slot(handle);if(!slot||slot->kind!=1)return -1;
            got=s.io.receive(s.io.context,slot->fd,out,n,nullptr);
        }else if(g.held)return -1;}
        if(got>=0)return uint32_t(got)>n?-1:got;
        if(got!=Busy&&got!=AP01_NET_AGAIN){s.error(Ap01NetEvent::Receive,got);return -1;}
    }while(budget.retry());return -1;
}
int32_t Ap01AppNetwork::send(void *p,int32_t handle,const uint8_t *in,uint32_t n,uint64_t deadline){
    auto &s=*(Ap01AppNetwork *)p;if(!in||!n||n>INT32_MAX||!s.io.send)return -1;
    Deadline budget(deadline,s.clockContext,s.clock,s.yield);if(!budget.attempts)return -1;
    do {
        int got=Busy;
        {Guard g(p);if(g){auto *slot=s.slot(handle);if(!slot||slot->kind!=1)return -1;
            got=s.io.send(s.io.context,slot->fd,in,n,nullptr);
        }else if(g.held)return -1;}
        if(got>=0)return uint32_t(got)>n?-1:got;
        if(got!=Busy&&got!=AP01_NET_AGAIN){s.error(Ap01NetEvent::Send,got);return -1;}
    }while(budget.retry());return -1;
}
int32_t Ap01AppNetwork::receiveFrom(void *p,int32_t handle,uint8_t *out,uint32_t n,Ap01Peer *peer){
    Guard g(p);auto &s=g.self;if(!g||!out||!n||n>INT32_MAX||!peer||!s.io.receive)return -1;
    auto *slot=s.slot(handle);if(!slot||slot->kind!=2)return -1;
    Ap01Peer native{};int got=s.io.receive(s.io.context,slot->fd,out,n,&native);
    s.error(Ap01NetEvent::Receive,got);
    if(got<0||uint32_t(got)>n||!native.port||native.reserved)return -1;
    memcpy(peer->ip,native.ip,4);peer->port=native.port;peer->reserved=0;return got;
}
int32_t Ap01AppNetwork::sendTo(void *p,int32_t handle,const uint8_t *in,uint32_t n,const Ap01Peer *peer){
    Guard g(p);auto &s=g.self;if(!g||(n&&!in)||n>INT32_MAX||!peer||!peer->port||peer->reserved||!s.io.send)return -1;
    auto *slot=s.slot(handle);if(!slot||slot->kind!=2)return -1;
    Ap01Peer native{};memcpy(native.ip,peer->ip,4);native.port=peer->port;
    int got=s.io.send(s.io.context,slot->fd,in,n,&native);s.error(Ap01NetEvent::Send,got);return got<0||uint32_t(got)!=n?-1:got;
}
