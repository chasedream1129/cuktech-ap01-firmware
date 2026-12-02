#pragma once
#include "boot_trace.h"
#include "native_filesystem.h"
#include "native_integrity.h"
#include <atomic>

// Three boot snapshots plus one provisional file. Only the boot worker uses VFS.
class Ap01BootLog {
public:
    static constexpr unsigned bytes=1024,banks=3,capacity=78;
private:
    static constexpr unsigned preserved=10;
    struct Event {uint32_t ms;Ap01BootEvent kind;int32_t value;bool pinned;};
    std::atomic_flag lock=ATOMIC_FLAG_INIT;
    std::atomic<bool> active{true};
    std::atomic<uint32_t> lost{0};
    Event events[capacity]{};
    int32_t latest[unsigned(Ap01BootEvent::Notice)+1]{};
    uint32_t seen=0, stockSeen=0, count=0, overwritten=0, revision=0;
    uint32_t savedRevision=0, savedBeat=0, savedContention=0, sequence=0, writeErrors=0;
    unsigned target=0;
    bool recovered=false;
    static const char *path(unsigned bank) {
        static const char *const names[]={"/bootlog.0","/bootlog.1","/bootlog.2"};
        return names[bank];
    }
    static uint32_t word(const uint8_t *p,unsigned i) {
        p+=i*4;return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;
    }
    static void put(uint8_t *p,unsigned i,uint32_t n) {
        for(unsigned j=0;j<4;++j)p[i*4+j]=uint8_t(n>>(j*8));
    }
    bool recover(LittleFSClass &fs,uint64_t boot) {
        unsigned latestBank=0;bool sameBoot=false;
        for(unsigned i=0;i<banks;++i) {
            int exists=fs.inspect(path(i));
            if(exists<0)return false;
            if(!exists)continue;
            File old=fs.open(path(i),"r");uint32_t length=0;
            if(!old.length(length))return false;
            if(length!=512&&length!=bytes)continue;
            uint8_t row[bytes];
            if(old.read(row,length)!=length)return false;
            if(memcmp(row,length==512?"ABL1":"ABL2",4)||!word(row,1)||word(row,6)>(length==512?36:capacity)||
               word(row,length/4-1)!=ap01_native_crc32(row,length-4))continue;
            if(word(row,1)>sequence){sequence=word(row,1);latestBank=i;}
            if((uint64_t(word(row,3))<<32|word(row,2))==boot) {target=i;sameBoot=true;}
        }
        if(!sameBoot)target=sequence?(latestBank+1)%banks:0;
        return recovered=true;
    }
public:
    bool tracing() const {return active.load(std::memory_order_relaxed);}
    void stop() {active.store(false,std::memory_order_release);}
    void note(Ap01BootEvent kind,int32_t value,uint32_t ms) {
        unsigned code=unsigned(kind);
        if(!tracing()||!code||code>=sizeof(latest)/sizeof(*latest))return;
        if(lock.test_and_set(std::memory_order_acquire)){lost.fetch_add(1,std::memory_order_relaxed);return;}
        uint32_t bit=uint32_t(1)<<code;
        if(code>=unsigned(Ap01BootEvent::Knob)||!(seen&bit)||latest[code]!=value) {
            seen|=bit;latest[code]=value;++revision;
            uint32_t stockKind=uint32_t(value)>>24;
            uint32_t stockBit=kind==Ap01BootEvent::StockLog&&stockKind>=1&&stockKind<=8?uint32_t(1)<<stockKind:0;
            bool pin=stockBit&&!(stockSeen&stockBit);
            stockSeen|=stockBit;
            if(count<capacity)++count;
            else {
                // Keep the initial observations and first native handoff of
                // each stock subtype even if frames fill the rest of the log.
                unsigned evict=preserved;
                while(events[evict].pinned)++evict;
                memmove(events+evict,events+evict+1,(count-evict-1)*sizeof(Event));
                ++overwritten;
            }
            events[count-1]={ms,kind,value,pin};
        }
        lock.clear(std::memory_order_release);
    }
    void save(LittleFSClass &fs,uint64_t boot,int slot,const char *build,uint32_t ms,uint32_t beat) {
        uint8_t row[bytes]={'A','B','L','2'};
        if(lock.test_and_set(std::memory_order_acquire))return;
        uint32_t snapshotRevision=revision;
        uint32_t contention=lost.load(std::memory_order_relaxed);
        if(!count||(snapshotRevision==savedRevision&&beat==savedBeat&&contention==savedContention)) {
            lock.clear(std::memory_order_release);return;
        }
        put(row,6,count);put(row,7,overwritten+contention);
        put(row,bytes/4-3,overwritten);put(row,bytes/4-2,contention);
        for(unsigned i=0;i<count;++i){
            const auto &e=events[i];unsigned offset=18+3*i;
            put(row,offset,e.ms);put(row,offset+1,unsigned(e.kind));put(row,offset+2,uint32_t(e.value));
        }
        lock.clear(std::memory_order_release);
        if(!fs.begin(false,"/resource",1,"resource")||(!recovered&&!recover(fs,boot))) {++writeErrors;return;}
        size_t total=fs.totalBytes(),used=fs.usedBytes();
        if(used>total||total-used<262144+8192||sequence==UINT32_MAX) {++writeErrors;return;}
        put(row,1,sequence+1);put(row,2,uint32_t(boot));put(row,3,uint32_t(boot>>32));
        put(row,4,uint32_t(slot));put(row,5,ms);put(row,8,beat);put(row,9,writeErrors);
        memcpy(row+40,build,32);put(row,bytes/4-1,ap01_native_crc32(row,bytes-4));
        constexpr const char *temporary="/bootlog.new";
        File file=fs.open(temporary,"w");
        if(!file||file.write(row,bytes)!=bytes){++writeErrors;return;}
        file.close();
        if(!fs.rename(temporary,path(target))) {++writeErrors;return;}
        ++sequence;savedRevision=snapshotRevision;savedBeat=beat;savedContention=contention;
    }
};
