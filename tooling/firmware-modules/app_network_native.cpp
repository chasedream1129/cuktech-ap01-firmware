#include "native_rom_addresses.h"
#include "native_network_port.h"
#include "native_io.h"
#include <string.h>
#define ROM_FN(address,type) ((type)(uintptr_t)(address))
namespace {
using namespace ap01_native;
int result(int n){
    if(n>=0)return n;
    int code=transportError();
    return code==-4||code==-11?AP01_NET_AGAIN:code;
}
int listen(uint16_t port,bool udp,void *context,Ap01NetEventSink sink){
    return listenerObserved(port,udp,context,sink);
}
int accept(void *,int fd){return result(ap01_native::accept(fd));}
int close(void *,int fd){return closeFdResult(fd);}
int poll(void *,int fd,unsigned events){
    PollFd p{};p.fd=fd;p.events=events;
    int n=ROM_FN(AP01_ROM_ADDR(0xa003f546),int (*)(PollFd *,unsigned,int))(&p,1,0);
    if(n<0){int code=result(n);return code==AP01_NET_AGAIN?0:code;}
    if(p.revents&events)return int(p.revents&events);
    return p.revents&(8|16|32)?AP01_NET_IO:0;
}
int receive(void *,int fd,uint8_t *bytes,uint32_t n,Ap01Peer *peer){
    if(!peer)return result(ROM_FN(AP01_ROM_ADDR(0xa010d6f6),int (*)(int,void *,size_t,int))(fd,bytes,n,0x40));
    Address address{};unsigned length=sizeof(address);
    int got=receiveFrom(fd,bytes,n,&address,&length);if(got<0)return result(got);
    if(length!=sizeof(address)||address.family!=2)return AP01_NET_IO;
    memcpy(peer->ip,&address.ip,4);peer->port=uint16_t(address.port>>8|address.port<<8);peer->reserved=0;return got;
}
int send(void *,int fd,const uint8_t *bytes,uint32_t n,const Ap01Peer *peer){
    Address address{};
    if(peer){address.family=2;address.port=uint16_t(peer->port>>8|peer->port<<8);memcpy(&address.ip,peer->ip,4);}
    return result(ROM_FN(AP01_ROM_ADDR(0xa003949c),int (*)(int,const void *,size_t,int,const void *,unsigned))
        (fd,bytes,n,0x40,peer?&address:nullptr,peer?sizeof(address):0));
}
}
Ap01AppNetworkPort ap01NativeAppNetworkPort(){return {nullptr,nullptr,accept,close,poll,receive,send,listen};}
