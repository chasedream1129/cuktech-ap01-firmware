#pragma once
#include <atomic>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

enum class Ap01UpdateKind : uint32_t { Rom, App, Uninstall };
enum class Ap01UpdatePhase : uint32_t {
    Idle, Uploading, Verifying, Installing, Ready, Rebooting, Trial,
    Succeeded, Failed, RollingBack, RolledBack, Unknown, Cancelled
};

struct Ap01UpdateSnapshot {
    Ap01UpdateKind kind=Ap01UpdateKind::Rom;
    Ap01UpdatePhase phase=Ap01UpdatePhase::Idle;
    uint32_t focus=0, received=0, total=0, packageOrdinal=0, packageCount=0;
    char transaction[68]={}, name[256]={}, error[48]={};
};

// Publishers hold the resident maintenance-operation lease. The UI timer
// reads independently and keeps its last view if a writer is preempted.
class Ap01UpdateProgress {
    static_assert(sizeof(Ap01UpdateSnapshot)%sizeof(uint32_t)==0);
    static constexpr unsigned wordCount=sizeof(Ap01UpdateSnapshot)/sizeof(uint32_t);
    Ap01UpdateSnapshot current{};
    std::atomic<uint32_t> revision{0}, words[wordCount]{};

    template <size_t N> static void copy(char (&out)[N],const char *value) {
        size_t n=0;
        while(n<N-1&&value[n]){out[n]=value[n];++n;}
        // Keep a complete UTF-8 character if the incoming display name exceeds storage.
        if(n==N-1)while(n&&(uint8_t(value[n])&0xc0)==0x80)--n;
        memset(out+n,0,N-n);
    }
public:
    // Last update phase drawn by the LVGL executor in this boot.
    std::atomic<Ap01UpdatePhase> drawn{Ap01UpdatePhase::Idle};
    void publish(Ap01UpdateKind kind,Ap01UpdatePhase phase,const char *transaction=nullptr,
                 const char *name=nullptr,uint32_t received=0,uint32_t total=0,
                 unsigned packageOrdinal=0,unsigned packageCount=0,const char *error=nullptr) {
        Ap01UpdateSnapshot next=current;
        bool newUpdate=kind!=current.kind||(transaction&&strncmp(transaction,current.transaction,sizeof(next.transaction)-1));
        bool newPackage=phase==Ap01UpdatePhase::Uploading&&packageOrdinal&&packageOrdinal!=current.packageOrdinal;
        if(newUpdate||newPackage)next.name[0]=0;
        if(transaction)copy(next.transaction,transaction);
        else if(newUpdate)next.transaction[0]=0;
        if(name)copy(next.name,name);
        if(error)copy(next.error,error);
        else next.error[0]=0;
        if(newUpdate||phase!=current.phase)++next.focus;
        next.kind=kind;next.phase=phase;
        next.received=received;next.total=total;
        next.packageOrdinal=packageOrdinal;next.packageCount=packageCount;
        if(!memcmp(&next,&current,sizeof(next)))return;
        revision.fetch_add(1,std::memory_order_seq_cst);
        for(unsigned i=0;i<wordCount;++i) {
            uint32_t value,old;
            memcpy(&value,(const uint8_t *)&next+4*i,4);
            memcpy(&old,(const uint8_t *)&current+4*i,4);
            if(value!=old)words[i].store(value,std::memory_order_seq_cst);
        }
        current=next;
        revision.fetch_add(1,std::memory_order_seq_cst);
    }

    bool read(Ap01UpdateSnapshot &out,uint32_t &seen) const {
        const uint32_t before=revision.load(std::memory_order_seq_cst);
        if((before&1)||before==seen)return false;
        Ap01UpdateSnapshot next;
        for(unsigned i=0;i<wordCount;++i) {
            uint32_t value=words[i].load(std::memory_order_seq_cst);
            memcpy((uint8_t *)&next+4*i,&value,4);
        }
        if(before!=revision.load(std::memory_order_seq_cst))return false;
        seen=before;out=next;return true;
    }
};
