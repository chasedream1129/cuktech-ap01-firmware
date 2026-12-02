#pragma once
#include "app_network_api.h"
#include "network_events.h"
#include <atomic>
enum { AP01_NET_AGAIN=-4096, AP01_NET_IO=-3 };
// Trusted resident transport. poll/send/receive must not block. accept must
// have a bounded timeout; the executor retains memory until its lease exits.
// Negative I/O result: AGAIN for retry, a negative socket error for a definitive transport failure.
struct Ap01AppNetworkPort {
    void *context=nullptr;
    int (*listen)(void *,uint16_t,bool)=nullptr;
    int (*accept)(void *,int)=nullptr;
    int (*close)(void *,int)=nullptr;
    int (*poll)(void *,int,unsigned)=nullptr;
    int (*receive)(void *,int,uint8_t *,uint32_t,Ap01Peer *)=nullptr;
    int (*send)(void *,int,const uint8_t *,uint32_t,const Ap01Peer *)=nullptr;
    int (*listenObserved)(uint16_t,bool,void *,Ap01NetEventSink)=nullptr;
};
Ap01AppNetworkPort ap01NativeAppNetworkPort();
