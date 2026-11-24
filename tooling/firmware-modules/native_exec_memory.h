#pragma once
#include "app_boot.h"
#include <stdlib.h>

// One UI loader owns this object for the entire boot. Allocations, including
// failed starts, remain live until reset; there is deliberately no unload API.
class Ap01NativeExecMemory {
    struct Image {uint32_t base=0,bytes=0;bool published=false;};
    Image images[8]{};
    uint32_t limit,used=0,count=0;
    void *(*allocate)(size_t);
    void (*release)(void *);
    static bool reserve(void *,const AppPackageView &,Ap01BootMemory &);
    static bool publish(void *,const Ap01BootMemory &,const AppPackageView &,Ap01AppEntries &);
public:
    explicit Ap01NativeExecMemory(uint32_t budget,
        void *(*alloc)(size_t)=malloc,void (*freeRejected)(void *)=free)
        :limit(budget),allocate(alloc),release(freeRejected){}
    Ap01BootPort port(){return {this,nullptr,reserve,publish};}
    uint32_t retainedBytes()const{return used;}
    uint32_t retainedImages()const{return count;}
};
