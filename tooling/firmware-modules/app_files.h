#pragma once
#include "native_vfs_api.h"
#include <atomic>
#include "app_write_gate.h"

// Platform-owned for a whole boot. The App gets only table(), never this class.
// Reuses the existing File/LittleFS C boundary without serialization or chunks.
class Ap01AppFiles {
    struct Slot {int handle=0,fd=-1;bool writable=false;};
    Ap01VfsOps io;
    const char *root;
    // Existing 16-descriptor budget, not a pool of file contents.
    Slot slots[16];
    uint32_t nextHandle=1;
    bool writable=false,failed=false;
    Ap01AppWriteGate *collection=nullptr;
    void *threadContext=nullptr;
    uintptr_t (*currentThread)(void *)=nullptr;
    std::atomic<uintptr_t> writeOwner{0};
    std::atomic_flag lock=ATOMIC_FLAG_INIT;
    struct Guard {
        Ap01AppFiles &self;bool held;
        explicit Guard(void *p):self(*(Ap01AppFiles *)p),held(!self.lock.test_and_set(std::memory_order_acquire)){}
        ~Guard(){if(held)self.lock.clear(std::memory_order_release);}
        explicit operator bool() const {return held&&!self.failed;}
    };
    struct Permit {
        Ap01AppWriteGate *gate=nullptr;bool allowed=false;
        explicit Permit(Guard &g,bool mutation=true){
            if(!g)return;
            if(!mutation){allowed=true;return;}
            uintptr_t owner=g.self.writeOwner.load(std::memory_order_acquire);
            if(owner){
                allowed=g.self.currentThread&&g.self.currentThread(g.self.threadContext)==owner;
                return;
            }
            if(g.self.collection){if(g.self.collection->enter()){gate=g.self.collection;allowed=true;}}
            else allowed=g.self.writable;
        }
        ~Permit(){if(gate)gate->leave();}
        explicit operator bool()const{return allowed;}
    };
    bool path(const char *) const;
    Slot *slot(int);
    static int prepare(void *,const char *);
    static int open(void *,const char *,unsigned);
    static int close(void *,int);
    static int read(void *,int,void *,size_t);
    static int write(void *,int,const void *,size_t);
    static int32_t seek(void *,int,int32_t,unsigned);
    static int32_t size(void *,int);
    static int exists(void *,const char *);
    static int mkdir(void *,const char *);
    static int remove(void *,const char *);
    static int rename(void *,const char *,const char *);
    static int capacity(void *,const char *,uint64_t *,uint64_t *);
public:
    Ap01AppFiles(const Ap01VfsOps &backend,const char *privateRoot):io(backend),root(privateRoot){}
    Ap01AppFiles(const Ap01AppFiles &)=delete;
    Ap01AppFiles &operator=(const Ap01AppFiles &)=delete;
    Ap01VfsOps table(){return {this,prepare,open,close,read,write,seek,size,exists,mkdir,remove,rename,capacity};}
    // Platform only: success means all earlier calls finished; held writers are
    // denied on their next call too. Busy returns false without changing policy.
    bool writes(bool allow);
    // Resident construction only, before exposing table(). No per-App override.
    void bindGate(Ap01AppWriteGate &gate){collection=&gate;}
    // Resident construction only. Zero identity refuses scoped admission.
    void threadIdentity(void *context,uintptr_t (*identity)(void *)){
        threadContext=context;currentThread=identity;
    }
    // Worker-only synchronous callback. False means no callback/no side effect;
    // true reports the callback's result separately, including real I/O failure.
    // A scope owns one collection lease; same-thread VFS mutations borrow it.
    // Other threads and nested scopes cannot borrow it. No callback exceptions.
    bool writeScope(int32_t (*callback)(void *),void *,int32_t &result);
};
