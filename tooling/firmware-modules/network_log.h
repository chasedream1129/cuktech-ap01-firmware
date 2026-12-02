// Firmware-owned binary snapshots. Only the log worker touches the filesystem.
#pragma once
#include "native_filesystem.h"
#include "native_integrity.h"
#include "network_events.h"
#include <atomic>

class Ap01NetworkLog {
public:
    static constexpr unsigned bytes = 192, recordsPerFile = 128, banks = 3;
    struct Service {
        int listen = -1;
        uint32_t accepted = 0, lastAccept = 0, closeBusy = 0, closed = 0, errors = 0;
        uint32_t lastErrorStage = 0, lastErrorTime = 0;
        int lastError = 0, occupancy = 0;
        uint32_t closeErrors = 0;
    };
private:
    std::atomic_flag lock = ATOMIC_FLAG_INIT;
    std::atomic<uint32_t> dropped{0};
    Service services[2]{};
    int wifi = 0, link = 0;
    uint32_t linkTime = 0, linkCount = 0, linkSample = 0;
    uint32_t wifiTime = 0, wifiCount = 0, changes = 0;
    uint32_t lastChanges = 0, writeErrors = 0, sequence = 0;
    unsigned bank = 0, count = 0;
    uint64_t lastAttempt = 0, lastSaved = 0;
    bool attempted = false, saved = false, recovered = false;
    std::atomic<uint32_t> durable{0}, failedWrites{0};
    static const char *path(unsigned i) {
        static const char *const names[] = {"/netlog.0","/netlog.1","/netlog.2"};
        return names[i];
    }
    static uint32_t word(const uint8_t *p) {
        return uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24;
    }
    static void put(uint8_t *p, unsigned i, uint32_t n) {
        for (unsigned j=0;j<4;++j) p[4*i+j]=uint8_t(n>>(8*j));
    }
    bool recover(LittleFSClass &fs) {
        unsigned latestBank=0, latestCount=0;
        uint32_t latest=0;
        for (unsigned i=0;i<banks;++i) {
            int exists=fs.inspect(path(i));
            if (exists<0) return false;
            if (!exists) continue;
            File file=fs.open(path(i),"r");
            uint32_t length=0;
            if (!file.length(length) || length>bytes*recordsPerFile) return false;
            unsigned valid=0;
            uint32_t previous=0;
            for (;valid<length/bytes;++valid) {
                uint8_t row[bytes];
                if (file.read(row,bytes)!=bytes) return false;
                if (memcmp(row,"ANL1",4) || word(row+bytes-4)!=ap01_native_crc32(row,bytes-4)) break;
                uint32_t seq=word(row+4);
                if (!seq || (valid && seq!=previous+1)) break;
                previous=seq;
            }
            if (previous>latest) {
                latest=previous;latestBank=i;
                // A partial write seals this bank. Its valid prefix remains exportable.
                latestCount=(valid*bytes==length)?valid:recordsPerFile;
            }
        }
        sequence=latest;bank=latestBank;count=latestCount;return true;
    }
public:
    void status(uint32_t &seq,uint32_t &errors,uint32_t &lost) const {
        seq=durable.load();errors=failedWrites.load();lost=dropped.load();
    }
    void note(unsigned service, Ap01NetEvent event, int value, uint32_t ms) {
        if (lock.test_and_set(std::memory_order_acquire)) {
            dropped.fetch_add(1,std::memory_order_relaxed);return;
        }
        if (service==2) {
            if (value>=100 || value<0) {
                linkSample=ms;
                if (value!=link || !linkCount) {link=value;linkTime=ms;++linkCount;++changes;}
            } else {wifi=value;wifiTime=ms;++wifiCount;++changes;}
        } else if (service<2) {
            Service &s=services[service];
            if (event==Ap01NetEvent::Listen && value>=0) {s.listen=value;++changes;}
            if (event==Ap01NetEvent::Accept && value==0) {++s.accepted;s.lastAccept=ms;}
            if (event==Ap01NetEvent::CloseBusy) {
                if (s.closeBusy==0) ++changes;
                ++s.closeBusy;
            }
            if (event==Ap01NetEvent::Close && value==0) ++s.closed;
            if (event==Ap01NetEvent::Occupancy) s.occupancy=value;
            if (value<0) {
                if (!s.errors || s.lastErrorStage!=uint32_t(event) || s.lastError!=value) ++changes;
                if (event==Ap01NetEvent::Close) ++s.closeErrors;
                ++s.errors;s.lastErrorStage=uint32_t(event);s.lastError=value;s.lastErrorTime=ms;
            }
        }
        lock.clear(std::memory_order_release);
    }
    void tick(LittleFSClass &fs,uint64_t boot,int slot,const char *build,uint64_t ms,uint32_t utc) {
        if (attempted && ms-lastAttempt<30000) return;
        uint8_t row[bytes]={'A','N','L','1'};
        if (lock.test_and_set(std::memory_order_acquire)) return;
        uint32_t revision=changes;
        if (saved && revision==lastChanges && ms-lastSaved<300000) {
            lock.clear(std::memory_order_release);return;
        }
        unsigned i=17;
        for (const Service &s:services) {
            for (uint32_t v:{uint32_t(s.listen),s.accepted,s.lastAccept,s.closeBusy,s.closed,s.errors,
                             s.lastErrorStage,s.lastErrorTime,uint32_t(s.lastError),uint32_t(s.occupancy)})
                put(row,i++,v);
        }
        put(row,46,linkSample);put(row,44,services[0].closeErrors);put(row,45,services[1].closeErrors);
        put(row,41,uint32_t(link));put(row,42,linkTime);put(row,43,linkCount);
        put(row,37,uint32_t(wifi));put(row,38,wifiTime);put(row,39,wifiCount);
        lock.clear(std::memory_order_release);
        lastAttempt=ms;attempted=true;
        if (!fs.begin(false,"/resource",1,"resource") || (!recovered && !recover(fs))) {failedWrites.store(++writeErrors);return;}
        recovered=true;
        size_t total=fs.totalBytes(),used=fs.usedBytes();
        if (used>total || total-used<262144+8192 || sequence==UINT32_MAX) {failedWrites.store(++writeErrors);return;}
        put(row,1,sequence+1);put(row,2,uint32_t(boot));put(row,3,uint32_t(boot>>32));
        put(row,4,uint32_t(ms));put(row,5,uint32_t(ms>>32));put(row,6,utc);put(row,7,uint32_t(slot));
        memcpy(row+32,build,32);
        put(row,16,dropped.load(std::memory_order_relaxed));put(row,40,writeErrors);
        put(row,bytes/4-1,ap01_native_crc32(row,bytes-4));
        unsigned target=count==recordsPerFile?(bank+1)%banks:bank;
        bool append=count>0 && count<recordsPerFile;
        File file=fs.open(path(target),append?"a":"w");
        if (!file || file.write(row,bytes)!=bytes) {
            failedWrites.store(++writeErrors);recovered=false;return;
        }
        bank=target;count=append?count+1:1;durable.store(++sequence);lastSaved=ms;lastChanges=revision;saved=true;
    }
};
