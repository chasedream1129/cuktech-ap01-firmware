#include "boot_log.h"
#include "test_app_file_store.h"
#include <cstdio>

namespace {bool failRename=false;}

int main() {
    char root[]="/tmp/ap01-bootlog-XXXXXX";assert(mkdtemp(root));
    Disk disk;auto ops=disk.ops();ops.prepare=[](void *,const char *){return 0;};
    ops.rename=[](void *p,const char *from,const char *to){return failRename?-1:Disk::rename(p,from,to);};
    LittleFSClass fs(ops,root);
    constexpr char build[]="0123456789abcdef0123456789abcdef";
    uint8_t row[Ap01BootLog::bytes]{};
    auto read=[&](const char *path) {
        File file=fs.open(path,"r");assert(file.read(row,sizeof(row))==sizeof(row));
    };
    auto word=[&](unsigned i) {
        auto *p=row+4*i;return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;
    };

    Ap01BootLog first;
    first.note(Ap01BootEvent::Brightness,15,0);
    first.note(Ap01BootEvent::Brightness,15,1);
    first.save(fs,101,0,build,2,0);
    read("/bootlog.0");
    assert(word(1)==1&&word(2)==101&&word(6)==1&&word(20)==15);
    for(int i=0;i<120;++i){
        if(i==15)first.note(Ap01BootEvent::StockLog,2<<24,i+10);
        if(i==16)first.note(Ap01BootEvent::StockLog,3<<24,i+10);
        first.note(Ap01BootEvent::Draw,i,i+10);
    }
    first.note(Ap01BootEvent::Health,0,150);

    failRename=true;
    first.save(fs,101,0,build,152,100);
    read("/bootlog.0");assert(word(1)==1&&word(6)==1);
    failRename=false;
    first.save(fs,101,0,build,154,120);
    read("/bootlog.0");
    assert(word(1)==2&&word(6)==78&&word(7)==46&&word(253)==46&&word(254)==0&&word(8)==120&&word(9)==1);
    assert(word(20)==15&&word(18+3*77)==150);
    unsigned stock=0;
    for(unsigned i=0;i<36;++i) {
        if(i)assert(word(18+3*i)>=word(18+3*(i-1)));
        if(word(19+3*i)==unsigned(Ap01BootEvent::StockLog)) {
            assert(word(20+3*i)==((2u+stock)<<24));
            ++stock;
        }
    }
    assert(stock==2);
    assert(word(255)==ap01_native_crc32(row,1020));

    for(unsigned boot=102;boot<105;++boot) {
        Ap01BootLog started;
        started.note(Ap01BootEvent::Trial,2,1);
        started.stop();started.note(Ap01BootEvent::Trial,5,2);
        started.save(fs,boot,1,build,2,0);
    }
    read("/bootlog.0");assert(word(1)==5&&word(2)==104&&word(6)==1&&word(20)==2);
    read("/bootlog.1");assert(word(1)==3&&word(2)==102);
    read("/bootlog.2");assert(word(1)==4&&word(2)==103);
    assert(fs.remove("/bootlog.0")&&fs.remove("/bootlog.1")&&fs.remove("/bootlog.2")&&!rmdir(root));
    std::puts("boot log: deduplication, bounded ordered ring, interrupted replacement, CRC and three-boot rotation passed");
}
