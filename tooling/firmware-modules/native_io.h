#ifndef AP01_NATIVE_IO_H
#define AP01_NATIVE_IO_H
#include <stddef.h>
#include <stdint.h>
#include "network_events.h"
namespace ap01_native {
struct PollFd {int32_t fd;uint32_t events,revents;void *privateFields[3];};
struct Address {uint16_t family,port;uint32_t ip;uint8_t padding[8];};
struct Clock {int32_t seconds,nanos;};
struct Flash {int32_t fd=-1,flip=0;};
uint64_t nowMs();
// Checked form for deadline-sensitive I/O. A valid boot-time zero is distinct
// from a failed/invalid ROM clock read; failure leaves the output unchanged.
bool monotonicMs(uint64_t &);
// Worker context only. Thread-local storage identity, zero on lookup failure;
// unlike __errno(), this never substitutes the global fallback errno slot.
uintptr_t threadIdentity();
void pause(unsigned ms);
void closeFd(int fd);
int closeFdResult(int fd);
int transportError(int fallback=-5);
bool randomBytes(void *,uint8_t *,size_t);
bool wifiMac(char (&text)[13]);
int wifiLinkState();
bool waitFd(int fd,unsigned events,uint64_t deadline);
int waitFdResult(int fd,unsigned events,uint64_t deadline);
int receive(void *,uint8_t *,size_t,uint64_t);
int receiveResult(void *,uint8_t *,size_t,uint64_t);
int send(void *,const uint8_t *,size_t,uint64_t);
int sendResult(void *,const uint8_t *,size_t,uint64_t);
int listener(unsigned port,bool udp=false);
int listenerObserved(unsigned port,bool udp,void *,Ap01NetEventSink);
int accept(int fd);
int receiveFrom(int fd,uint8_t *,size_t,Address *,unsigned *);
int sendTo(int fd,const void *,size_t,const Address *,unsigned);
int thread(uint32_t *,const char *,void *(*)(void *),unsigned,void *);
bool firmwareBusy();
const char *updateSlot();
int flashOpen(Flash *,uint32_t);
int flashWrite(Flash *,uint32_t,const void *,uint32_t);
int flashVerify(Flash *,uint32_t);
void flashClose(Flash *);
void reboot();
bool mainHook(void (*)(void *),unsigned);
void registerStock(void *,void (*)(void *),unsigned,void *);
}
#endif
